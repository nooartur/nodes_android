using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace nodes_android;

internal sealed class NodeBackupManifest
{
    [JsonPropertyName("format")] public string Format { get; set; } = "2p2-node-backup";
    [JsonPropertyName("version")] public int Version { get; set; } = 1;
    [JsonPropertyName("node_id")] public string NodeId { get; set; } = string.Empty;
    [JsonPropertyName("created")] public long Created { get; set; }
    [JsonPropertyName("files")] public List<NodeBackupFile> Files { get; set; } = new();
}

internal sealed class NodeBackupFile
{
    [JsonPropertyName("path")] public string Path { get; set; } = string.Empty;
    [JsonPropertyName("size")] public long Size { get; set; }
    [JsonPropertyName("sha256")] public string Sha256 { get; set; } = string.Empty;
}

internal sealed record NodeBackupCandidate(string Name, string LocalPath, string NodeId, long Created);
internal sealed record NodeBackupResult(bool Success, string Message, string? NodeId = null);

internal static class NodeBackupService
{
    private const string ManifestName = "backup.manifest.json";
    private static readonly SemaphoreSlim Gate = new(1, 1);

    public static async Task<NodeBackupResult> CreateAsync(CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            Directory.CreateDirectory(FileSystem.CacheDirectory);
            var state = NodeState.LoadOrCreate();
            var temporary = Path.Combine(FileSystem.CacheDirectory,
                $"2p2-node-{state.NodeId}-{DateTimeOffset.UtcNow:yyyyMMddHHmmss}.2p2backup");
            var files = CollectFiles().ToList();
            var manifest = new NodeBackupManifest
            {
                NodeId = state.NodeId,
                Created = DateTimeOffset.UtcNow.ToUnixTimeSeconds()
            };

            await using (var output = new FileStream(temporary, FileMode.Create, FileAccess.ReadWrite, FileShare.None))
            using (var archive = new ZipArchive(output, ZipArchiveMode.Create, leaveOpen: false))
            {
                foreach (var file in files)
                {
                    var relative = Path.GetRelativePath(FileSystem.AppDataDirectory, file).Replace('\\', '/');
                    var info = new FileInfo(file);
                    var hash = await Sha256Async(file, cancellationToken);
                    manifest.Files.Add(new NodeBackupFile { Path = relative, Size = info.Length, Sha256 = hash });
                    var entry = archive.CreateEntry("data/" + relative, CompressionLevel.Optimal);
                    await using var entryStream = entry.Open();
                    await using var input = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                    await input.CopyToAsync(entryStream, cancellationToken);
                }

                var manifestEntry = archive.CreateEntry(ManifestName, CompressionLevel.Optimal);
                await using var manifestStream = manifestEntry.Open();
                await JsonSerializer.SerializeAsync(manifestStream, manifest, cancellationToken: cancellationToken);
            }

            var published = await PublishAsync(temporary, Path.GetFileName(temporary), cancellationToken);
            File.Delete(temporary);
            NodeState.AppendEvent($"GUI_BACKUP_CREATE node={state.NodeId} files={files.Count}");
            return new NodeBackupResult(true, published, state.NodeId);
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"GUI_BACKUP_FAIL {ex.GetType().Name}: {ex.Message}");
            return new NodeBackupResult(false, ex.Message);
        }
        finally
        {
            Gate.Release();
        }
    }

    public static async Task<NodeBackupCandidate?> FindLatestAsync(CancellationToken cancellationToken = default)
    {
        Directory.CreateDirectory(FileSystem.CacheDirectory);
#if ANDROID
        if (Android.OS.Build.VERSION.SdkInt >= Android.OS.BuildVersionCodes.Q)
        {
            var found = await FindLatestModernAndroidAsync(cancellationToken);
            return found ?? await PickBackupAsync(cancellationToken);
        }
        return await FindLatestLegacyAndroidAsync(cancellationToken);
#else
        return await PickBackupAsync(cancellationToken);
#endif
    }

    public static async Task<NodeBackupResult> RestoreAsync(
        NodeBackupCandidate candidate,
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        var staging = Path.Combine(FileSystem.CacheDirectory, "restore-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(staging);
            var manifest = await ReadManifestAsync(candidate.LocalPath, cancellationToken);
            if (manifest.Format != "2p2-node-backup" || manifest.Version != 1 ||
                manifest.NodeId.Length != 32 || !manifest.NodeId.All(Uri.IsHexDigit))
                return new NodeBackupResult(false, "Unsupported or invalid backup");

            using var archive = ZipFile.OpenRead(candidate.LocalPath);
            foreach (var file in manifest.Files)
            {
                var relative = NormalizeRelative(file.Path);
                var entry = archive.GetEntry("data/" + relative) ??
                            throw new InvalidDataException("Missing backup entry: " + relative);
                var target = Path.Combine(staging, relative.Replace('/', Path.DirectorySeparatorChar));
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                await using var input = entry.Open();
                await using (var output = File.Create(target))
                    await input.CopyToAsync(output, cancellationToken);
                if (new FileInfo(target).Length != file.Size ||
                    !string.Equals(await Sha256Async(target, cancellationToken), file.Sha256, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("Backup checksum failed: " + relative);
            }

            var identity = Path.Combine(staging, "identity.dat");
            if (!File.Exists(identity) || File.ReadAllText(identity).Trim() != manifest.NodeId)
                return new NodeBackupResult(false, "identity.dat does not match manifest");

            var localCredential = Path.Combine(staging, "local_credential.json");
            if (!File.Exists(localCredential))
                return new NodeBackupResult(false, "Backup does not contain local_credential.json");
            using (var credentialJson = JsonDocument.Parse(await File.ReadAllTextAsync(localCredential, cancellationToken)))
            {
                var root = credentialJson.RootElement;
                if (!root.TryGetProperty("version", out var version) || version.GetInt32() != 2 ||
                    !root.TryGetProperty("node_id", out var protectedNode) ||
                    protectedNode.GetString() != manifest.NodeId)
                    return new NodeBackupResult(false, "Local credential does not match backup identity");
            }

            foreach (var file in manifest.Files)
            {
                var relative = NormalizeRelative(file.Path);
                var source = Path.Combine(staging, relative.Replace('/', Path.DirectorySeparatorChar));
                var destination = Path.Combine(FileSystem.AppDataDirectory,
                    relative.Replace('/', Path.DirectorySeparatorChar));
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                File.Copy(source, destination, overwrite: true);
            }

            NodeState.AppendEvent($"GUI_BACKUP_RESTORE node={manifest.NodeId} files={manifest.Files.Count}");
            return new NodeBackupResult(true, "Node data restored", manifest.NodeId);
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            return new NodeBackupResult(false, ex.Message);
        }
        finally
        {
            if (Directory.Exists(staging)) Directory.Delete(staging, recursive: true);
            Gate.Release();
        }
    }

    private static IEnumerable<string> CollectFiles()
    {
        var root = FileSystem.AppDataDirectory;
        foreach (var name in new[] { "identity.dat", "local_credential.json", "bootstrap.dat", "peers.dat", "softpeers.dat", "network_rules.dat", "relay_permissions.dat", "crypto_state.dat" })
        {
            var path = Path.Combine(root, name);
            if (File.Exists(path)) yield return path;
        }
        foreach (var path in Directory.GetFiles(root, "*.log", SearchOption.TopDirectoryOnly)) yield return path;
        var mail = Path.Combine(root, "mail");
        if (Directory.Exists(mail))
            foreach (var path in Directory.GetFiles(mail, "*", SearchOption.AllDirectories)) yield return path;
        var transactions = Path.Combine(root, "transactions");
        if (Directory.Exists(transactions))
            foreach (var path in Directory.GetFiles(transactions, "*.txn", SearchOption.TopDirectoryOnly)) yield return path;
    }

    private static async Task<NodeBackupManifest> ReadManifestAsync(string path, CancellationToken cancellationToken)
    {
        using var archive = ZipFile.OpenRead(path);
        var entry = archive.GetEntry(ManifestName) ?? throw new InvalidDataException("Backup manifest is missing");
        await using var stream = entry.Open();
        return await JsonSerializer.DeserializeAsync<NodeBackupManifest>(stream, cancellationToken: cancellationToken) ??
               throw new InvalidDataException("Backup manifest is invalid");
    }

    private static string NormalizeRelative(string value)
    {
        var normalized = value.Replace('\\', '/').TrimStart('/');
        if (normalized.Length == 0 || normalized.Split('/').Any(part => part is "" or "." or ".."))
            throw new InvalidDataException("Unsafe backup path");
        return normalized;
    }

    private static async Task<string> Sha256Async(string path, CancellationToken cancellationToken)
    {
        await using var input = File.OpenRead(path);
        var hash = await SHA256.HashDataAsync(input, cancellationToken);
        return Convert.ToHexString(hash).ToLowerInvariant();
    }

    private static async Task<string> PublishAsync(string path, string name, CancellationToken cancellationToken)
    {
#if ANDROID
        return Android.OS.Build.VERSION.SdkInt >= Android.OS.BuildVersionCodes.Q
            ? await PublishModernAndroidAsync(path, name, cancellationToken)
            : await PublishLegacyAndroidAsync(path, name, cancellationToken);
#else
        var destination = Path.Combine(FileSystem.AppDataDirectory, name);
        File.Copy(path, destination, overwrite: true);
        return destination;
#endif
    }

    private static async Task<NodeBackupCandidate?> PickBackupAsync(CancellationToken cancellationToken)
    {
        var selected = await FilePicker.Default.PickAsync(new PickOptions { PickerTitle = "Find 2P2 node backup" });
        if (selected is null) return null;
        var local = Path.Combine(FileSystem.CacheDirectory, Guid.NewGuid().ToString("N") + ".2p2backup");
        await using (var input = await selected.OpenReadAsync())
        await using (var output = File.Create(local))
            await input.CopyToAsync(output, cancellationToken);
        var manifest = await ReadManifestAsync(local, cancellationToken);
        return new NodeBackupCandidate(selected.FileName, local, manifest.NodeId, manifest.Created);
    }

#if ANDROID
    [System.Runtime.Versioning.SupportedOSPlatform("android29.0")]
    private static async Task<NodeBackupCandidate?> FindLatestModernAndroidAsync(CancellationToken cancellationToken)
    {
        var resolver = Android.App.Application.Context.ContentResolver ??
                       throw new InvalidOperationException("Content resolver unavailable");
        var collection = Android.Provider.MediaStore.Downloads.ExternalContentUri;
        var projection = new[] { Android.Provider.IBaseColumns.Id,
            Android.Provider.MediaStore.IMediaColumns.DisplayName,
            Android.Provider.MediaStore.IMediaColumns.DateAdded };
        using var cursor = resolver.Query(collection, projection,
            $"{Android.Provider.MediaStore.IMediaColumns.DisplayName} LIKE ?",
            new[] { "2p2-node-%.2p2backup" },
            $"{Android.Provider.MediaStore.IMediaColumns.DateAdded} DESC");
        if (cursor is null || !cursor.MoveToFirst()) return null;
        var id = cursor.GetLong(cursor.GetColumnIndexOrThrow(Android.Provider.IBaseColumns.Id));
        var name = cursor.GetString(cursor.GetColumnIndexOrThrow(
            Android.Provider.MediaStore.IMediaColumns.DisplayName)) ?? "node.2p2backup";
        var uri = Android.Content.ContentUris.WithAppendedId(collection, id) ??
                  throw new IOException("Backup URI is invalid");
        var local = Path.Combine(FileSystem.CacheDirectory, Guid.NewGuid().ToString("N") + ".2p2backup");
        await using (var input = resolver.OpenInputStream(uri) ?? throw new IOException("Cannot open backup"))
        await using (var output = File.Create(local))
            await input.CopyToAsync(output, cancellationToken);
        var manifest = await ReadManifestAsync(local, cancellationToken);
        return new NodeBackupCandidate(name, local, manifest.NodeId, manifest.Created);
    }

    private static async Task<NodeBackupCandidate?> FindLatestLegacyAndroidAsync(CancellationToken cancellationToken)
    {
        var permission = await Permissions.RequestAsync<Permissions.StorageRead>();
        if (permission != PermissionStatus.Granted) throw new UnauthorizedAccessException("Storage permission is required");
        var directory = LegacyBackupDirectory();
        if (!Directory.Exists(directory)) return null;
        var path = Directory.GetFiles(directory, "2p2-node-*.2p2backup")
            .OrderByDescending(File.GetLastWriteTimeUtc).FirstOrDefault();
        if (path is null) return null;
        var manifest = await ReadManifestAsync(path, cancellationToken);
        return new NodeBackupCandidate(Path.GetFileName(path), path, manifest.NodeId, manifest.Created);
    }

    [System.Runtime.Versioning.SupportedOSPlatform("android29.0")]
    private static async Task<string> PublishModernAndroidAsync(
        string path, string name, CancellationToken cancellationToken)
    {
        var resolver = Android.App.Application.Context.ContentResolver ??
                       throw new InvalidOperationException("Content resolver unavailable");
        var values = new Android.Content.ContentValues();
        values.Put(Android.Provider.MediaStore.IMediaColumns.DisplayName, name);
        values.Put(Android.Provider.MediaStore.IMediaColumns.MimeType, "application/zip");
        values.Put(Android.Provider.MediaStore.IMediaColumns.RelativePath,
            Android.OS.Environment.DirectoryDownloads + "/2p2");
        values.Put(Android.Provider.MediaStore.IMediaColumns.IsPending, 1);
        var uri = resolver.Insert(Android.Provider.MediaStore.Downloads.ExternalContentUri, values) ??
                  throw new IOException("Cannot create backup in Downloads");
        await using (var input = File.OpenRead(path))
        await using (var output = resolver.OpenOutputStream(uri) ?? throw new IOException("Cannot write backup"))
            await input.CopyToAsync(output, cancellationToken);
        values.Clear();
        values.Put(Android.Provider.MediaStore.IMediaColumns.IsPending, 0);
        resolver.Update(uri, values, null, null);
        return "Backup saved to Downloads/2p2";
    }

    private static async Task<string> PublishLegacyAndroidAsync(
        string path, string name, CancellationToken cancellationToken)
    {
        var permission = await Permissions.RequestAsync<Permissions.StorageWrite>();
        if (permission != PermissionStatus.Granted) throw new UnauthorizedAccessException("Storage permission is required");
        var directory = LegacyBackupDirectory();
        Directory.CreateDirectory(directory);
        var destination = Path.Combine(directory, name);
        await using var input = File.OpenRead(path);
        await using var output = File.Create(destination);
        await input.CopyToAsync(output, cancellationToken);
        return "Backup saved to Downloads/2p2";
    }

    private static string LegacyBackupDirectory()
    {
#pragma warning disable CA1422
        var downloads = Android.OS.Environment.GetExternalStoragePublicDirectory(
            Android.OS.Environment.DirectoryDownloads)?.AbsolutePath ??
                        throw new IOException("Downloads directory unavailable");
#pragma warning restore CA1422
        return Path.Combine(downloads, "2p2");
    }
#endif
}
