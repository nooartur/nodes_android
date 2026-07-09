using System.Runtime.InteropServices;

namespace nodes_android;

internal sealed record ArtifactRecord(
    string Hash,
    string Name,
    long Size,
    string Platform,
    string Architecture,
    long Timestamp,
    string SourceNodeId,
    string LocalPath)
{
    public string ToCatalogLine()
    {
        return $"{Hash} {Name} {Size} {Platform} {Architecture} {Timestamp} {SourceNodeId} {LocalPath}";
    }
}

internal sealed record ArtifactRegistrationResult(bool Success, bool Added, ArtifactRecord? Artifact, string Message);

internal static class SelfArtifactStore
{
    private const long MaximumIncomingArtifactSize = 1024L * 1024 * 1024;
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private static readonly object CatalogLock = new();

    public static ArtifactRecord? Current { get; private set; }

    public static Task<ArtifactRegistrationResult> RegisterInstalledAsync(
        string nodeId,
        CancellationToken cancellationToken = default)
    {
        return RegisterAsync(
            nodeId,
            GetInstalledArtifactPath(),
            GetPlatform(),
            GetArchitecture(),
            cancellationToken);
    }

    internal static async Task<ArtifactRegistrationResult> RegisterAsync(
        string nodeId,
        string sourcePath,
        string platform,
        string architecture,
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            if (string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
            {
                var message = "installed binary not found";
                NodeState.AppendEvent("SELF_ARTIFACT_FAIL " + message);
                return new ArtifactRegistrationResult(false, false, null, message);
            }

            var source = new FileInfo(sourcePath);
            var name = SanitizeToken(source.Name);
            var safePlatform = SanitizeToken(platform);
            var safeArchitecture = SanitizeToken(architecture);
            var hash = $"{safePlatform}_{safeArchitecture}_{name}_{source.Length}";
            var root = FileSystem.AppDataDirectory;
            var museum = Path.Combine(root, "museum");
            var museumPath = Path.Combine(museum, hash);
            Directory.CreateDirectory(museum);

            var existing = LoadArtifacts().FirstOrDefault(item => item.Hash == hash);
            var copied = await EnsureMuseumCopyAsync(source.FullName, museumPath, source.Length, cancellationToken);
            if (!copied)
            {
                var message = "museum copy verification failed";
                NodeState.AppendEvent($"SELF_ARTIFACT_FAIL hash={hash} {message}");
                return new ArtifactRegistrationResult(false, false, null, message);
            }

            if (existing is not null)
            {
                Current = existing with { SourceNodeId = nodeId, LocalPath = museumPath };
                if (!string.Equals(existing.SourceNodeId, nodeId, StringComparison.OrdinalIgnoreCase) ||
                    !string.Equals(existing.LocalPath, museumPath, StringComparison.Ordinal))
                {
                    lock (CatalogLock)
                    {
                        var records = LoadArtifacts().ToList();
                        var index = records.FindIndex(item => item.Hash == existing.Hash);
                        if (index >= 0) records[index] = Current;
                        File.WriteAllLines(Path.Combine(root, "artifacts.dat"),
                            records.Select(item => item.ToCatalogLine()));
                    }
                }
                NodeState.AppendEvent($"SELF_ARTIFACT_EXISTS hash={hash} size={source.Length}");
                return new ArtifactRegistrationResult(true, false, Current, "artifact already registered");
            }

            var artifact = new ArtifactRecord(
                hash,
                name,
                source.Length,
                safePlatform,
                safeArchitecture,
                DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
                nodeId,
                museumPath);

            lock (CatalogLock)
            {
                File.AppendAllText(
                    Path.Combine(root, "artifacts.dat"),
                    artifact.ToCatalogLine() + Environment.NewLine);
            }
            Current = artifact;
            NodeState.AppendEvent($"SELF_ARTIFACT_NEW hash={hash} size={source.Length}");
            NodeState.AppendEvent($"MUSEUM_COPY {museumPath}");
            return new ArtifactRegistrationResult(true, true, artifact, "artifact registered");
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"SELF_ARTIFACT_FAIL {ex.GetType().Name}: {ex.Message}");
            return new ArtifactRegistrationResult(false, false, null, ex.Message);
        }
        finally
        {
            Gate.Release();
        }
    }

    public static IReadOnlyList<ArtifactRecord> LoadArtifacts()
    {
        lock (CatalogLock)
        {
            var path = Path.Combine(FileSystem.AppDataDirectory, "artifacts.dat");
            if (!File.Exists(path))
            {
                return Array.Empty<ArtifactRecord>();
            }

            var result = new List<ArtifactRecord>();
            foreach (var line in File.ReadAllLines(path))
            {
                var parts = line.Split(' ', 8, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                if (parts.Length != 8 || !long.TryParse(parts[2], out var size) || !long.TryParse(parts[5], out var timestamp))
                {
                    continue;
                }

                result.Add(new ArtifactRecord(
                    parts[0], parts[1], size, parts[3], parts[4], timestamp, parts[6], parts[7]));
            }

            return result;
        }
    }

    internal static async Task<ArtifactRegistrationResult> ReceiveStreamAsync(
        Stream stream,
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        string? temporaryPath = null;
        try
        {
            var header = await ReadStreamHeaderAsync(stream, cancellationToken);
            if (!header.TryGetValue("hash", out var hash) || !IsSafeToken(hash) ||
                !header.TryGetValue("name", out var name) ||
                !header.TryGetValue("size", out var sizeText) || !long.TryParse(sizeText, out var size) ||
                size <= 0 || size > MaximumIncomingArtifactSize ||
                !header.TryGetValue("platform", out var platform) ||
                !header.TryGetValue("arch", out var architecture) ||
                !header.TryGetValue("timestamp", out var timestampText) || !long.TryParse(timestampText, out var timestamp) ||
                !header.TryGetValue("source", out var sourceNodeId))
            {
                return new ArtifactRegistrationResult(false, false, null, "invalid stream metadata");
            }

            var museum = Path.Combine(FileSystem.AppDataDirectory, "museum");
            Directory.CreateDirectory(museum);
            var destination = Path.Combine(museum, hash);
            temporaryPath = destination + "." + Guid.NewGuid().ToString("N") + ".tmp";
            await using (var output = new FileStream(
                             temporaryPath, FileMode.CreateNew, FileAccess.Write, FileShare.None,
                             8192, FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                var remaining = size;
                var buffer = new byte[8192];
                while (remaining > 0)
                {
                    var read = await stream.ReadAsync(
                        buffer.AsMemory(0, (int)Math.Min(buffer.Length, remaining)), cancellationToken);
                    if (read == 0)
                    {
                        return new ArtifactRegistrationResult(false, false, null, "stream ended before declared size");
                    }

                    await output.WriteAsync(buffer.AsMemory(0, read), cancellationToken);
                    remaining -= read;
                }

                await output.FlushAsync(cancellationToken);
            }

            File.Move(temporaryPath, destination, overwrite: true);
            temporaryPath = null;
            var existing = LoadArtifacts().FirstOrDefault(item => item.Hash == hash);
            var artifact = new ArtifactRecord(
                hash, SanitizeToken(name), size, SanitizeToken(platform), SanitizeToken(architecture),
                timestamp, SanitizeToken(sourceNodeId), destination);
            if (existing is null)
            {
                lock (CatalogLock)
                {
                    File.AppendAllText(
                        Path.Combine(FileSystem.AppDataDirectory, "artifacts.dat"),
                        artifact.ToCatalogLine() + Environment.NewLine);
                }
            }

            return new ArtifactRegistrationResult(true, existing is null, artifact, "artifact received");
        }
        finally
        {
            if (temporaryPath is not null && File.Exists(temporaryPath))
            {
                File.Delete(temporaryPath);
            }

            Gate.Release();
        }
    }

    private static async Task<Dictionary<string, string>> ReadStreamHeaderAsync(
        Stream stream,
        CancellationToken cancellationToken)
    {
        var bytes = new List<byte>();
        while (bytes.Count < 64 * 1024)
        {
            var one = new byte[1];
            var read = await stream.ReadAsync(one, cancellationToken);
            if (read == 0)
            {
                throw new EndOfStreamException("stream header is incomplete");
            }

            bytes.Add(one[0]);
            var count = bytes.Count;
            if (count >= 2 && bytes[count - 2] == (byte)'\n' && bytes[count - 1] == (byte)'\n')
            {
                break;
            }
        }

        var lines = System.Text.Encoding.UTF8.GetString(bytes.ToArray())
            .Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n');
        if (lines.Length == 0 || lines[0] != "NOO/1 STREAM")
        {
            throw new InvalidDataException("unsupported stream header");
        }

        return lines.Skip(1).Where(line => line.Contains('='))
            .Select(line => line.Split('=', 2))
            .ToDictionary(parts => parts[0], parts => parts[1], StringComparer.Ordinal);
    }

    private static bool IsSafeToken(string value)
    {
        return value.Length is > 0 and <= 255 && value.All(character =>
            char.IsLetterOrDigit(character) || character is '_' or '-' or '.');
    }

    private static async Task<bool> EnsureMuseumCopyAsync(
        string sourcePath,
        string museumPath,
        long expectedSize,
        CancellationToken cancellationToken)
    {
        if (File.Exists(museumPath) && new FileInfo(museumPath).Length == expectedSize)
        {
            return true;
        }

        var temporaryPath = museumPath + ".tmp";
        try
        {
            await using (var source = new FileStream(
                             sourcePath, FileMode.Open, FileAccess.Read, FileShare.Read,
                             128 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan))
            await using (var destination = new FileStream(
                             temporaryPath, FileMode.Create, FileAccess.Write, FileShare.None,
                             128 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                await source.CopyToAsync(destination, 128 * 1024, cancellationToken);
                await destination.FlushAsync(cancellationToken);
            }

            if (new FileInfo(temporaryPath).Length != expectedSize)
            {
                File.Delete(temporaryPath);
                return false;
            }

            File.Move(temporaryPath, museumPath, overwrite: true);
            return File.Exists(museumPath) && new FileInfo(museumPath).Length == expectedSize;
        }
        finally
        {
            if (File.Exists(temporaryPath))
            {
                File.Delete(temporaryPath);
            }
        }
    }

    private static string SanitizeToken(string value)
    {
        var sanitized = new string(value.Select(ch => char.IsWhiteSpace(ch) ? '_' : ch).ToArray());
        return string.IsNullOrWhiteSpace(sanitized) ? "unknown" : sanitized;
    }

    private static string GetPlatform()
    {
#if ANDROID
        return "android";
#else
        return "test";
#endif
    }

    private static string GetArchitecture()
    {
#if ANDROID
        var abi = Android.OS.Build.SupportedAbis?.FirstOrDefault();
        if (!string.IsNullOrWhiteSpace(abi))
        {
            return NormalizeArchitecture(abi);
        }
#endif
        return NormalizeArchitecture(RuntimeInformation.ProcessArchitecture.ToString());
    }

    private static string NormalizeArchitecture(string value)
    {
        return value.Trim().ToLowerInvariant() switch
        {
            "x86_64" or "amd64" or "x64" => "x64",
            "arm64-v8a" or "aarch64" or "arm64" => "arm64",
            "armeabi-v7a" or "armv7" or "arm" => "arm",
            "i686" or "i386" or "x86" => "x86",
            var architecture => architecture.Replace('-', '_')
        };
    }

    private static string GetInstalledArtifactPath()
    {
#if ANDROID
        return Android.App.Application.Context.ApplicationInfo?.SourceDir ?? string.Empty;
#else
        return Environment.ProcessPath ?? string.Empty;
#endif
    }
}
