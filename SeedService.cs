using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Reflection;
using System.Text;
using System.Text.Json;

namespace nodes_android;

internal sealed record SeedOperationResult(bool Success, string Message, string Url);

internal static class SeedService
{
    private const int DefaultHttpPort = 40227;
    private const string TemplateResourceName = "nodes_android.seed.template.html";
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private static TcpListener? listener;
    private static CancellationTokenSource? serverCancellation;
    private static Task? serverTask;
    private static string selfNodeId = string.Empty;
    private static int selfNodePort;
    private static string selfIp = "127.0.0.1";
    private static int httpPort = DefaultHttpPort;
    private static string advertisedSeedUrl = string.Empty;

    public static bool IsHttpRunning => listener is not null;
    public static string SeedUrl => advertisedSeedUrl;
    public static string SeedFilePath => Path.Combine(FileSystem.AppDataDirectory, "seed.html");

    private static string LocalSeedUrl => $"http://{selfIp}:{httpPort}/seed.html";

    internal static void SetHttpPortForTests(int port)
    {
        if (listener is null && port > 0)
        {
            httpPort = port;
        }
    }

    public static async Task<SeedOperationResult> InitializeAsync(
        string nodeId,
        int nodePort,
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            SetSelf(nodeId, nodePort);
            var generated = await GenerateFilesCoreAsync(force: false, cancellationToken);
            if (!generated.Success)
            {
                return generated;
            }

            if (AndroidNodeTransport.IsBootstrapMode && File.Exists(EnabledMarkerPath()))
            {
                return StartHttpCore();
            }

            if (!AndroidNodeTransport.IsBootstrapMode && File.Exists(EnabledMarkerPath()))
            {
                File.Delete(EnabledMarkerPath());
            }

            return generated;
        }
        finally
        {
            Gate.Release();
        }
    }

    public static async Task<SeedOperationResult> EnableHttpAsync(
        string nodeId,
        int nodePort,
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            SetSelf(nodeId, nodePort);
            var generated = await GenerateFilesCoreAsync(force: true, cancellationToken);
            if (!generated.Success)
            {
                return generated;
            }

            if (!AndroidNodeTransport.IsBootstrapMode)
            {
                var marker = EnabledMarkerPath();
                if (File.Exists(marker)) File.Delete(marker);
                return new SeedOperationResult(
                    true,
                    string.IsNullOrWhiteSpace(SeedUrl)
                        ? "seed files ready; bootstrap URL is unavailable"
                        : "seed files ready; distribution delegated to bootstrap",
                    SeedUrl);
            }

            var started = StartHttpCore();
            if (started.Success)
            {
                await File.WriteAllTextAsync(EnabledMarkerPath(), "enabled", cancellationToken);
            }

            return started;
        }
        finally
        {
            Gate.Release();
        }
    }

    public static async Task<SeedOperationResult> RegenerateAsync(
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            return await GenerateFilesCoreAsync(force: true, cancellationToken);
        }
        finally
        {
            Gate.Release();
        }
    }

    public static async Task DisableHttpAsync()
    {
        await StopHttpAsync(preserveEnabledSetting: false);
    }

    public static async Task StopHttpAsync(bool preserveEnabledSetting)
    {
        await Gate.WaitAsync();
        try
        {
            var task = serverTask;
            serverCancellation?.Cancel();
            listener?.Stop();
            listener = null;
            serverTask = null;

            if (task is not null)
            {
                try { await task.WaitAsync(TimeSpan.FromSeconds(2)); }
                catch (OperationCanceledException) { }
                catch (TimeoutException) { }
            }

            serverCancellation?.Dispose();
            serverCancellation = null;

            var marker = EnabledMarkerPath();
            if (!preserveEnabledSetting && File.Exists(marker))
            {
                File.Delete(marker);
            }

            NodeState.AppendEvent("SEED_HTTP_STOP");
        }
        finally
        {
            Gate.Release();
        }
    }

    private static void SetSelf(string nodeId, int nodePort)
    {
        selfNodeId = nodeId;
        selfNodePort = nodePort;
        selfIp = DetectSeedIp();
    }

    private static async Task<SeedOperationResult> GenerateFilesCoreAsync(
        bool force,
        CancellationToken cancellationToken)
    {
        if (string.IsNullOrWhiteSpace(selfNodeId) || selfNodePort <= 0)
        {
            return new SeedOperationResult(false, "node identity or port is unavailable", string.Empty);
        }

        try
        {
            var isDistributor = AndroidNodeTransport.IsBootstrapMode;
            var bootstrapNodes = BuildBootstrapNodes(includeSelf: isDistributor);
            IReadOnlyList<ArtifactRecord> artifacts = isDistributor
                ? SelfArtifactStore.LoadArtifacts()
                : Array.Empty<ArtifactRecord>();
            advertisedSeedUrl = isDistributor
                ? LocalSeedUrl
                : bootstrapNodes.Select(BuildSeedUrl).FirstOrDefault() ?? string.Empty;
            var json = BuildBootstrapJson(bootstrapNodes, artifacts);
            var html = await BuildSeedHtmlAsync(json, cancellationToken);

            await WriteFileAsync(Path.Combine(FileSystem.AppDataDirectory, "bootstrap.json"), json, force, cancellationToken);
            await WriteFileAsync(Path.Combine(FileSystem.AppDataDirectory, "seed.html"), html, force, cancellationToken);

            NodeState.AppendEvent($"SEED_FILES {(force ? "RECREATED" : "READY")} nodes={bootstrapNodes.Count} artifacts={artifacts.Count}");
            return new SeedOperationResult(true, "seed files ready", SeedUrl);
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            NodeState.AppendEvent($"SEED_FILES_FAIL {ex.GetType().Name}: {ex.Message}");
            return new SeedOperationResult(false, ex.Message, string.Empty);
        }
    }

    private static IReadOnlyList<SeedBootstrapNode> BuildBootstrapNodes(bool includeSelf)
    {
        var nodes = new List<SeedBootstrapNode>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in NodeState.LoadBootstraps())
        {
            if (seen.Add(item.NodeId))
            {
                nodes.Add(new SeedBootstrapNode(item.NodeId, item.Ip, item.Port, httpPort));
            }
        }

        if (includeSelf)
        {
            nodes.RemoveAll(item => item.NodeId.Equals(selfNodeId, StringComparison.OrdinalIgnoreCase));
            nodes.Insert(0, new SeedBootstrapNode(selfNodeId, selfIp, selfNodePort, httpPort));
        }

        return nodes;
    }

    private static string BuildSeedUrl(SeedBootstrapNode node) =>
        $"http://{node.Ip}:{node.HttpPort}/seed.html";

    private static string BuildBootstrapJson(
        IReadOnlyList<SeedBootstrapNode> bootstrapNodes,
        IReadOnlyList<ArtifactRecord> artifacts)
    {
        var data = new
        {
            network = "2p2",
            version = "1",
            bootstrap_nodes = bootstrapNodes.Select(node => new
            {
                node_id = node.NodeId,
                ip = node.Ip,
                port = node.Port,
                http_port = node.HttpPort,
                endpoint = $"{node.Ip}:{node.Port}",
                seed_url = BuildSeedUrl(node),
                bootstrap_json_url = $"http://{node.Ip}:{node.HttpPort}/bootstrap.json"
            }),
            artifacts = artifacts.Select(artifact => new
            {
                os = artifact.Platform,
                arch = artifact.Architecture,
                name = artifact.Name,
                version = "0.1",
                hash = artifact.Hash,
                url = "/museum/" + artifact.Hash,
                size = artifact.Size
            })
        };

        return JsonSerializer.Serialize(data, new JsonSerializerOptions { WriteIndented = true }) + Environment.NewLine;
    }

    private static async Task<string> BuildSeedHtmlAsync(string json, CancellationToken cancellationToken)
    {
        await using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(TemplateResourceName)
                                 ?? throw new InvalidOperationException("seed.html template is missing");
        using var reader = new StreamReader(stream, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
        var template = await reader.ReadToEndAsync(cancellationToken);
        const string marker = "<script id=\"seed-data\" type=\"application/json\">";
        var markerIndex = template.IndexOf(marker, StringComparison.Ordinal);
        if (markerIndex < 0)
        {
            throw new InvalidDataException("seed-data marker is missing");
        }

        var dataStart = markerIndex + marker.Length;
        var dataEnd = template.IndexOf("</script>", dataStart, StringComparison.Ordinal);
        if (dataEnd < 0)
        {
            throw new InvalidDataException("seed-data closing tag is missing");
        }

        var scriptSafeJson = json.Replace("<", "\\u003c", StringComparison.Ordinal)
            .Replace(">", "\\u003e", StringComparison.Ordinal);
        return template[..dataStart] + Environment.NewLine + scriptSafeJson + template[dataEnd..];
    }

    private static async Task WriteFileAsync(
        string path,
        string content,
        bool force,
        CancellationToken cancellationToken)
    {
        if (!force && File.Exists(path) && await File.ReadAllTextAsync(path, cancellationToken) == content)
        {
            return;
        }

        var temporaryPath = path + ".tmp";
        await File.WriteAllTextAsync(temporaryPath, content, new UTF8Encoding(false), cancellationToken);
        File.Move(temporaryPath, path, overwrite: true);
    }

    private static SeedOperationResult StartHttpCore()
    {
        if (!AndroidNodeTransport.IsBootstrapMode)
        {
            return new SeedOperationResult(false, "only a bootstrap node may distribute artifacts", SeedUrl);
        }

        if (listener is not null)
        {
            return new SeedOperationResult(true, "seed HTTP already running", SeedUrl);
        }

        try
        {
            listener = new TcpListener(IPAddress.Any, httpPort);
            listener.Start(16);
            serverCancellation = new CancellationTokenSource();
            serverTask = HttpLoopAsync(listener, serverCancellation.Token);
            NodeState.AppendEvent($"SEED_HTTP_START {SeedUrl}");
            return new SeedOperationResult(true, "seed HTTP started", SeedUrl);
        }
        catch (Exception ex)
        {
            listener?.Stop();
            listener = null;
            NodeState.AppendEvent($"SEED_HTTP_FAIL {ex.GetType().Name}: {ex.Message}");
            return new SeedOperationResult(false, ex.Message, string.Empty);
        }
    }

    private static async Task HttpLoopAsync(TcpListener activeListener, CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            try
            {
                var client = await activeListener.AcceptTcpClientAsync(cancellationToken);
                _ = HandleClientAsync(client, cancellationToken);
            }
            catch (OperationCanceledException)
            {
                return;
            }
            catch (Exception ex)
            {
                if (!cancellationToken.IsCancellationRequested)
                {
                    NodeState.AppendEvent($"SEED_HTTP_ERROR {ex.GetType().Name}: {ex.Message}");
                }
            }
        }
    }

    private static async Task HandleClientAsync(TcpClient client, CancellationToken cancellationToken)
    {
        using (client)
        {
            try
            {
                var stream = client.GetStream();
                using var reader = new StreamReader(stream, Encoding.ASCII, false, 4096, leaveOpen: true);
                var requestLine = await reader.ReadLineAsync(cancellationToken);
                if (string.IsNullOrWhiteSpace(requestLine))
                {
                    return;
                }

                var parts = requestLine.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length < 2 || parts[0] != "GET")
                {
                    await WriteTextResponseAsync(stream, 405, "Method Not Allowed", "text/plain; charset=utf-8",
                        "Method Not Allowed\n", cancellationToken);
                    return;
                }

                var route = parts[1].Split('?', '#')[0];
                switch (route)
                {
                    case "/":
                    case "/seed.html":
                        await WriteFileResponseAsync(stream, Path.Combine(FileSystem.AppDataDirectory, "seed.html"),
                            "text/html; charset=utf-8", null, cancellationToken);
                        return;
                    case "/bootstrap.json":
                        await WriteFileResponseAsync(stream, Path.Combine(FileSystem.AppDataDirectory, "bootstrap.json"),
                            "application/json; charset=utf-8", null, cancellationToken);
                        return;
                    case "/bootstrap.dat":
                        await WriteTextResponseAsync(stream, 200, "OK", "application/octet-stream",
                            BuildRuntimeBootstrapDat(), cancellationToken, "bootstrap.dat");
                        return;
                }

                const string museumPrefix = "/museum/";
                if (route.StartsWith(museumPrefix, StringComparison.Ordinal))
                {
                    if (!AndroidNodeTransport.IsBootstrapMode)
                    {
                        await WriteTextResponseAsync(stream, 403, "Forbidden", "text/plain; charset=utf-8",
                            "Artifact distribution is available through bootstrap nodes only.\n", cancellationToken);
                        return;
                    }

                    var hash = route[museumPrefix.Length..];
                    if (hash.Length > 0 && hash.All(ch => char.IsLetterOrDigit(ch) || ch is '_' or '-' or '.'))
                    {
                        var artifact = SelfArtifactStore.LoadArtifacts().FirstOrDefault(item => item.Hash == hash);
                        if (artifact is not null)
                        {
                            await WriteFileResponseAsync(stream, artifact.LocalPath, "application/octet-stream",
                                artifact.Name, cancellationToken);
                            return;
                        }
                    }
                }

                await WriteTextResponseAsync(stream, 404, "Not Found", "text/plain; charset=utf-8",
                    "Not Found\n", cancellationToken);
            }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                NodeState.AppendEvent($"SEED_HTTP_CLIENT_FAIL {ex.GetType().Name}: {ex.Message}");
            }
        }
    }

    private static string BuildRuntimeBootstrapDat()
    {
        return string.Join('\n', BuildBootstrapNodes(includeSelf: AndroidNodeTransport.IsBootstrapMode)
            .Select(node => $"{node.NodeId} {node.Ip}:{node.Port}")) + "\n";
    }

    private static async Task WriteFileResponseAsync(
        NetworkStream stream,
        string path,
        string contentType,
        string? downloadName,
        CancellationToken cancellationToken)
    {
        if (!File.Exists(path))
        {
            await WriteTextResponseAsync(stream, 404, "Not Found", "text/plain; charset=utf-8",
                "Not Found\n", cancellationToken);
            return;
        }

        var file = new FileInfo(path);
        await WriteHeadersAsync(stream, 200, "OK", contentType, file.Length, downloadName, cancellationToken);
        await using var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read,
            128 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan);
        await input.CopyToAsync(stream, 128 * 1024, cancellationToken);
    }

    private static async Task WriteTextResponseAsync(
        NetworkStream stream,
        int code,
        string status,
        string contentType,
        string body,
        CancellationToken cancellationToken,
        string? downloadName = null)
    {
        var bytes = Encoding.UTF8.GetBytes(body);
        await WriteHeadersAsync(stream, code, status, contentType, bytes.Length, downloadName, cancellationToken);
        await stream.WriteAsync(bytes, cancellationToken);
    }

    private static async Task WriteHeadersAsync(
        NetworkStream stream,
        int code,
        string status,
        string contentType,
        long contentLength,
        string? downloadName,
        CancellationToken cancellationToken)
    {
        var disposition = string.IsNullOrWhiteSpace(downloadName)
            ? string.Empty
            : $"Content-Disposition: attachment; filename=\"{downloadName.Replace("\"", "_", StringComparison.Ordinal)}\"\r\n";
        var header = $"HTTP/1.1 {code} {status}\r\n" +
                     $"Content-Type: {contentType}\r\n" +
                     $"Content-Length: {contentLength}\r\n" +
                     disposition +
                     "Connection: close\r\n" +
                     "Access-Control-Allow-Origin: *\r\n\r\n";
        await stream.WriteAsync(Encoding.ASCII.GetBytes(header), cancellationToken);
    }

    private static string DetectSeedIp()
    {
        try
        {
            foreach (var network in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (network.OperationalStatus != OperationalStatus.Up ||
                    network.NetworkInterfaceType is NetworkInterfaceType.Loopback or NetworkInterfaceType.Tunnel)
                {
                    continue;
                }

                foreach (var address in network.GetIPProperties().UnicastAddresses)
                {
                    if (address.Address.AddressFamily == AddressFamily.InterNetwork &&
                        !IPAddress.IsLoopback(address.Address))
                    {
                        return address.Address.ToString();
                    }
                }
            }
        }
        catch
        {
        }

        return "127.0.0.1";
    }

    private static string EnabledMarkerPath()
    {
        return Path.Combine(FileSystem.AppDataDirectory, "seed.enabled");
    }
}

internal sealed record SeedBootstrapNode(string NodeId, string Ip, int Port, int HttpPort);
