using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ABitmap = Android.Graphics.Bitmap;
using ABitmapConfig = Android.Graphics.Bitmap.Config;
using ABitmapFormat = Android.Graphics.Bitmap.CompressFormat;

namespace nodes_android;

internal sealed record PictureIdentityArtifact(
    string NodeId,
    long LogBytes,
    int PointCount,
    string LargePath,
    string PreviewPath,
    bool Simulated);

internal static class PictureIdentityService
{
    private const string AlgorithmVersion = "deterministic-ifs-v1";
    private const int CanvasSize = 1024;
    private const int PreviewSize = 128;
    private static readonly SemaphoreSlim RenderLock = new(1, 1);
    private static PictureIdentityArtifact? ownArtifact;

    public static string OwnPreviewPath => Path.Combine(NodeState.GetStorageRoot(), "picture_identity_preview.png");

    public static async Task<PictureIdentityArtifact> EnsureOwnAsync(bool force = false)
    {
        var state = NodeState.LoadOrCreate();
        var bytes = File.Exists(state.LogPath) ? new FileInfo(state.LogPath).Length : 0;
        ownArtifact = await GenerateAsync(state.NodeId, bytes, false, force);
        return ownArtifact;
    }

    public static Task<PictureIdentityArtifact> GetOwnAsync() =>
        ownArtifact is not null && File.Exists(ownArtifact.LargePath) && File.Exists(ownArtifact.PreviewPath)
            ? Task.FromResult(ownArtifact)
            : EnsureOwnAsync();

    public static Task<PictureIdentityArtifact> SimulateAsync(string nodeId, long logBytes) =>
        GenerateAsync(NormalizeNodeId(nodeId), Math.Max(0, logBytes), true, true);

    public static ImageSource FreshSource(string path) =>
        ImageSource.FromStream(() => new MemoryStream(File.ReadAllBytes(path), writable: false));

    private static async Task<PictureIdentityArtifact> GenerateAsync(
        string nodeId, long logBytes, bool simulated, bool force)
    {
        await RenderLock.WaitAsync();
        try
        {
            var root = NodeState.GetStorageRoot();
            var stem = simulated ? "picture_identity_simulated" : "picture_identity";
            var largePath = Path.Combine(root, stem + ".png");
            var previewPath = Path.Combine(root, stem + "_preview.png");
            var cachePath = Path.Combine(root, stem + ".json");

            if (!force && File.Exists(largePath) && File.Exists(previewPath) && File.Exists(cachePath))
            {
                try
                {
                    var cached = JsonSerializer.Deserialize<PictureIdentityCache>(await File.ReadAllTextAsync(cachePath));
                    if (cached is not null && cached.Algorithm == AlgorithmVersion &&
                        cached.NodeId.Equals(nodeId, StringComparison.OrdinalIgnoreCase) &&
                        cached.LogBytes == logBytes)
                    {
                        return new PictureIdentityArtifact(nodeId, logBytes, cached.PointCount,
                            largePath, previewPath, simulated);
                    }
                }
                catch
                {
                    // A damaged cache only means that the deterministic image is rebuilt.
                }
            }

            var started = DateTimeOffset.UtcNow;
            var rendered = await Task.Run(() => Render(nodeId, logBytes, largePath, previewPath));
            var cache = new PictureIdentityCache(AlgorithmVersion, nodeId, logBytes, rendered.PointCount);
            await File.WriteAllTextAsync(cachePath, JsonSerializer.Serialize(cache));
            NodeState.Log("PICTURE_IDENTITY",
                $"{(simulated ? "simulate" : "recreate")} node={nodeId} bytes={logBytes} " +
                $"points={rendered.PointCount} ms={(DateTimeOffset.UtcNow - started).TotalMilliseconds:F0}");
            return new PictureIdentityArtifact(nodeId, logBytes, rendered.PointCount,
                largePath, previewPath, simulated);
        }
        finally
        {
            RenderLock.Release();
        }
    }

    private static RenderResult Render(string nodeId, long logBytes, string largePath, string previewPath)
    {
        var parsed = ParseNodeId(nodeId);
        var maps = BuildMaps(parsed.Lengths, parsed.Angles);
        var palette = BuildPalette(parsed.Colors);
        var pointCount = Math.Clamp(
            (int)(1600.0 * Math.Pow(Math.Log2(1.0 + Math.Max(0, logBytes)), 2.0)),
            4096,
            CanvasSize * CanvasSize);

        const int burnIn = 64;
        var seed = Fnv1a64(nodeId + ":ifs-v1");
        var boundsState = seed;
        var x = 0.0;
        var y = 0.0;
        var minX = double.MaxValue;
        var maxX = double.MinValue;
        var minY = double.MaxValue;
        var maxY = double.MinValue;
        for (var n = 0; n < pointCount + burnIn; n++)
        {
            var kind = PickTransform(ref boundsState);
            Apply(maps[kind], ref x, ref y);
            if (n < burnIn) continue;
            minX = Math.Min(minX, x); maxX = Math.Max(maxX, x);
            minY = Math.Min(minY, y); maxY = Math.Max(maxY, y);
        }

        var padX = Math.Max(0.001, (maxX - minX) * 0.07);
        var padY = Math.Max(0.001, (maxY - minY) * 0.07);
        minX -= padX; maxX += padX; minY -= padY; maxY += padY;
        var fit = Math.Min((CanvasSize - 2.0) / (maxX - minX), (CanvasSize - 2.0) / (maxY - minY));
        var usedWidth = (maxX - minX) * fit;
        var usedHeight = (maxY - minY) * fit;
        var offsetX = (CanvasSize - usedWidth) / 2.0;
        var offsetY = (CanvasSize - usedHeight) / 2.0;

        var density = new ushort[4][];
        for (var i = 0; i < density.Length; i++) density[i] = new ushort[CanvasSize * CanvasSize];
        var drawState = seed;
        x = y = 0.0;
        for (var n = 0; n < pointCount + burnIn; n++)
        {
            var kind = PickTransform(ref drawState);
            Apply(maps[kind], ref x, ref y);
            if (n < burnIn) continue;
            var px = (int)Math.Round((x - minX) * fit + offsetX);
            var py = (int)Math.Round((maxY - y) * fit + offsetY);
            AddDensity(density[kind], px, py);
            AddDensity(density[kind], px + 1, py);
            AddDensity(density[kind], px, py + 1);
        }

        var pixels = new int[CanvasSize * CanvasSize];
        for (var index = 0; index < pixels.Length; index++)
        {
            var red = 0.0; var green = 0.0; var blue = 0.0; var alpha = 0.0;
            for (var kind = 0; kind < 4; kind++)
            {
                var count = density[kind][index];
                if (count == 0) continue;
                var energy = 1.0 - Math.Exp(-count * 0.68);
                red += energy * palette[kind].R;
                green += energy * palette[kind].G;
                blue += energy * palette[kind].B;
                alpha += energy * 0.86;
            }
            var a = ToByte(Math.Pow(Math.Min(1.0, alpha), 0.86) * 255.0);
            var r = ToByte(Math.Pow(Math.Min(1.0, red / 255.0), 0.82) * 255.0);
            var g = ToByte(Math.Pow(Math.Min(1.0, green / 255.0), 0.82) * 255.0);
            var b = ToByte(Math.Pow(Math.Min(1.0, blue / 255.0), 0.82) * 255.0);
            pixels[index] = unchecked((int)((uint)a << 24 | (uint)r << 16 | (uint)g << 8 | (uint)b));
        }

        var bitmapConfig = ABitmapConfig.Argb8888
            ?? throw new PlatformNotSupportedException("ARGB8888 bitmap format is unavailable");
        using var bitmap = ABitmap.CreateBitmap(CanvasSize, CanvasSize, bitmapConfig)
            ?? throw new InvalidOperationException("Unable to create picture identity bitmap");
        bitmap.SetPixels(pixels, 0, CanvasSize, 0, 0, CanvasSize, CanvasSize);
        SavePng(bitmap, largePath);
        using var preview = ABitmap.CreateScaledBitmap(bitmap, PreviewSize, PreviewSize, true)
            ?? throw new InvalidOperationException("Unable to create picture identity preview");
        SavePng(preview, previewPath);
        return new RenderResult(pointCount);
    }

    private static void AddDensity(ushort[] density, int x, int y)
    {
        if ((uint)x >= CanvasSize || (uint)y >= CanvasSize) return;
        var index = y * CanvasSize + x;
        if (density[index] < ushort.MaxValue) density[index]++;
    }

    private static void SavePng(ABitmap bitmap, string path)
    {
        var temporary = path + ".tmp";
        using (var stream = File.Create(temporary))
        {
            var pngFormat = ABitmapFormat.Png
                ?? throw new PlatformNotSupportedException("PNG bitmap encoding is unavailable");
            if (!bitmap.Compress(pngFormat, 100, stream))
                throw new IOException("Unable to encode picture identity PNG");
        }
        File.Move(temporary, path, true);
    }

    private static string NormalizeNodeId(string value)
    {
        var normalized = value.Trim().ToLowerInvariant();
        if (normalized.Length != 32 || normalized.Any(ch => !Uri.IsHexDigit(ch)))
            throw new ArgumentException("Node ID must contain exactly 32 hexadecimal characters");
        return normalized;
    }

    private static ParsedNode ParseNodeId(string nodeId)
    {
        nodeId = NormalizeNodeId(nodeId);
        var lengths = new int[4]; var angles = new int[4]; var colors = new int[4];
        for (var i = 0; i < 4; i++)
        {
            var block = nodeId.Substring(i * 8, 8);
            lengths[i] = Convert.ToInt32(block[..3], 16);
            angles[i] = Convert.ToInt32(block.Substring(3, 3), 16);
            colors[i] = Convert.ToInt32(block.Substring(6, 2), 16);
        }
        return new ParsedNode(lengths, angles, colors);
    }

    private static AffineMap[] BuildMaps(int[] lengths, int[] angles)
    {
        var basis = new[]
        {
            new AffineMap(0, 0, 0, .16, 0, 0),
            new AffineMap(.85, .04, -.04, .85, 0, 1.60),
            new AffineMap(.20, -.26, .23, .22, 0, 1.60),
            new AffineMap(-.15, .28, .26, .24, 0, .44)
        };
        var maps = new AffineMap[4];
        for (var i = 0; i < 4; i++)
        {
            var scale = .94 + lengths[i] / 4095.0 * .10;
            var delta = (-7.0 + angles[i] / 4095.0 * 14.0) * Math.PI / 180.0;
            var cs = Math.Cos(delta); var sn = Math.Sin(delta); var map = basis[i];
            maps[i] = new AffineMap(
                scale * (cs * map.A - sn * map.C), scale * (cs * map.B - sn * map.D),
                scale * (sn * map.A + cs * map.C), scale * (sn * map.B + cs * map.D),
                map.Tx, map.Ty);
        }
        return maps;
    }

    private static Rgb[] BuildPalette(int[] colors)
    {
        var result = new Rgb[4];
        for (var i = 0; i < 4; i++)
            result[i] = CorrectColor(new Rgb(colors[i], colors[(i + 1) % 4], colors[(i + 2) % 4]));
        return result;
    }

    private static Rgb CorrectColor(Rgb rgb)
    {
        var r = rgb.R / 255.0; var g = rgb.G / 255.0; var b = rgb.B / 255.0;
        var max = Math.Max(r, Math.Max(g, b)); var min = Math.Min(r, Math.Min(g, b));
        var delta = max - min;
        var hue = delta == 0 ? 0 : max == r ? 60 * (((g - b) / delta) % 6) :
            max == g ? 60 * ((b - r) / delta + 2) : 60 * ((r - g) / delta + 4);
        if (hue < 0) hue += 360;
        var saturation = max == 0 ? 0 : delta / max;
        saturation = Math.Max(.62, saturation); max = Math.Max(.72, max);
        var chroma = max * saturation; var part = chroma * (1 - Math.Abs((hue / 60) % 2 - 1)); var m = max - chroma;
        (double rr, double gg, double bb) = hue switch
        {
            < 60 => (chroma, part, 0.0),
            < 120 => (part, chroma, 0.0),
            < 180 => (0.0, chroma, part),
            < 240 => (0.0, part, chroma),
            < 300 => (part, 0.0, chroma),
            _ => (chroma, 0.0, part)
        };
        return new Rgb(ToByte((rr + m) * 255), ToByte((gg + m) * 255), ToByte((bb + m) * 255));
    }

    private static int PickTransform(ref ulong state)
    {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        var value = state / (double)ulong.MaxValue;
        return value < .025 ? 0 : value < .740 ? 1 : value < .870 ? 2 : 3;
    }

    private static void Apply(AffineMap map, ref double x, ref double y)
    {
        var nextX = map.A * x + map.B * y + map.Tx;
        y = map.C * x + map.D * y + map.Ty;
        x = nextX;
    }

    private static ulong Fnv1a64(string value)
    {
        var hash = 14695981039346656037UL;
        foreach (var item in Encoding.UTF8.GetBytes(value)) { hash ^= item; hash *= 1099511628211UL; }
        return hash == 0 ? 0x9E3779B97F4A7C15UL : hash;
    }

    private static int ToByte(double value) => Math.Clamp((int)Math.Round(value), 0, 255);

    private sealed record PictureIdentityCache(string Algorithm, string NodeId, long LogBytes, int PointCount);
    private sealed record ParsedNode(int[] Lengths, int[] Angles, int[] Colors);
    private readonly record struct AffineMap(double A, double B, double C, double D, double Tx, double Ty);
    private readonly record struct Rgb(int R, int G, int B);
    private readonly record struct RenderResult(int PointCount);
}
