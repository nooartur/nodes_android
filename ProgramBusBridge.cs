using System.Text;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace nodes_android;

internal sealed record ProgramWireMessage(
    string MessageId,
    string ProgramId,
    string Command,
    string Kind,
    string CorrelationId,
    string GameId,
    string Payload);

internal sealed record ProgramOutboundMessage(ProgramWireMessage Message, string PeerNodeId);

internal static class ProgramWireProtocol
{
    private const string Magic = "NOO-PROGRAM/1";
    private const int MaximumPayloadBytes = 4 * 1024 * 1024;
    private static readonly HashSet<string> ValidKinds =
        new(StringComparer.Ordinal) { "request", "response", "event", "ack" };

    public static bool IsProgramWire(string value) =>
        value.StartsWith(Magic + "\n", StringComparison.Ordinal);

    public static bool IsValidToken(string value, int maximumLength = 128)
    {
        if (string.IsNullOrEmpty(value) || value.Length > maximumLength) return false;
        foreach (var character in value)
        {
            if (!(character is >= 'a' and <= 'z') &&
                !(character is >= 'A' and <= 'Z') &&
                !(character is >= '0' and <= '9') &&
                character is not ('-' or '_' or '.' or '/' or ':'))
                return false;
        }
        return true;
    }

    public static bool TrySerialize(ProgramWireMessage message, out string wire, out string error)
    {
        wire = string.Empty;
        if (!IsValidToken(message.MessageId) || !IsValidToken(message.ProgramId) ||
            !IsValidToken(message.Command, 64) || !ValidKinds.Contains(message.Kind) ||
            (message.CorrelationId.Length != 0 && !IsValidToken(message.CorrelationId)) ||
            (message.GameId.Length != 0 && !IsValidToken(message.GameId)))
        {
            error = "invalid program message metadata";
            return false;
        }

        var payloadBytes = Encoding.UTF8.GetByteCount(message.Payload);
        if (payloadBytes > MaximumPayloadBytes)
        {
            error = "program message payload is too large";
            return false;
        }

        wire = $"{Magic}\n" +
               $"message_id={message.MessageId}\n" +
               $"program_id={message.ProgramId}\n" +
               $"command={message.Command}\n" +
               $"kind={message.Kind}\n" +
               $"correlation_id={message.CorrelationId}\n" +
               $"game_id={message.GameId}\n" +
               $"payload_size={payloadBytes}\n\n{message.Payload}";
        error = string.Empty;
        return true;
    }

    public static bool TryParse(string wire, out ProgramWireMessage message, out string error)
    {
        message = new ProgramWireMessage("", "", "", "", "", "", "");
        if (!IsProgramWire(wire))
        {
            error = "not a program message";
            return false;
        }

        var separator = wire.IndexOf("\n\n", StringComparison.Ordinal);
        if (separator < 0)
        {
            error = "program message header is incomplete";
            return false;
        }

        var fields = new Dictionary<string, string>(StringComparer.Ordinal);
        var lines = wire[..separator].Split('\n');
        if (lines.Length == 0 || lines[0] != Magic)
        {
            error = "unsupported program message version";
            return false;
        }
        foreach (var line in lines.Skip(1))
        {
            var equals = line.IndexOf('=');
            if (equals <= 0 || !fields.TryAdd(line[..equals], line[(equals + 1)..]))
            {
                error = "invalid or repeated program message field";
                return false;
            }
        }

        var required = new[] { "message_id", "program_id", "command", "kind", "correlation_id", "game_id", "payload_size" };
        if (required.Any(key => !fields.ContainsKey(key)) || fields.Count != required.Length ||
            !int.TryParse(fields["payload_size"], out var declaredSize) || declaredSize < 0 ||
            declaredSize > MaximumPayloadBytes)
        {
            error = "invalid program message fields";
            return false;
        }

        var payload = wire[(separator + 2)..];
        if (Encoding.UTF8.GetByteCount(payload) != declaredSize)
        {
            error = "program message payload size differs";
            return false;
        }

        message = new ProgramWireMessage(fields["message_id"], fields["program_id"],
            fields["command"], fields["kind"], fields["correlation_id"], fields["game_id"], payload);
        if (!IsValidToken(message.MessageId) || !IsValidToken(message.ProgramId) ||
            !IsValidToken(message.Command, 64) || !ValidKinds.Contains(message.Kind) ||
            (message.CorrelationId.Length != 0 && !IsValidToken(message.CorrelationId)) ||
            (message.GameId.Length != 0 && !IsValidToken(message.GameId)))
        {
            error = "invalid program message metadata";
            return false;
        }

        error = string.Empty;
        return true;
    }
}

internal sealed class NodeProgramBus : IDisposable
{
    private readonly object gate = new();
    private bool isOpen;

    public bool IsOpen { get { lock (gate) return isOpen; } }
    public string DatabasePath { get; private set; } = string.Empty;

    public bool Open(string path, out string error)
    {
        lock (gate)
        {
            try
            {
                if (isOpen) { error = string.Empty; return true; }
                var directory = Path.GetDirectoryName(path);
                if (!string.IsNullOrEmpty(directory)) Directory.CreateDirectory(directory);
                if (!NativeNodeProgramBus.Initialize(path, out error)) return false;
                DatabasePath = path;
                isOpen = true;
                return true;
            }
            catch (Exception exception)
            {
                error = exception.Message;
                return false;
            }
        }
    }

    public T WithExternalAccess<T>(Func<T> action)
    {
        lock (gate) return action();
    }

    public bool EnqueueInbound(ProgramWireMessage message, string peerNodeId, long createdAt, out string error)
    {
        lock (gate) return EnsureOpen(out error) &&
            NativeNodeProgramBus.EnqueueInbound(DatabasePath, message, peerNodeId, createdAt, out error);
    }

    public ProgramOutboundMessage? ClaimOutbound(string consumerId, long now, out string error)
    {
        lock (gate)
        {
            if (!EnsureOpen(out error)) return null;
            return NativeNodeProgramBus.ClaimOutbound(DatabasePath, consumerId, now, out error);
        }
    }

    public bool CompleteOutbound(string messageId, long now, out string error)
    {
        lock (gate) return EnsureOpen(out error) &&
            NativeNodeProgramBus.CompleteOutbound(DatabasePath, messageId, now, out error);
    }

    public bool FailOutbound(string messageId, long now, string reason, out string error)
    {
        lock (gate) return EnsureOpen(out error) &&
            NativeNodeProgramBus.FailOutbound(DatabasePath, messageId, now, reason, out error);
    }

    public bool PublishRuntimeValue(string key, string value, long now, out string error)
    {
        lock (gate) return EnsureOpen(out error) &&
            NativeNodeProgramBus.PublishRuntime(DatabasePath, key, value, now, out error);
    }

    public bool PublishService(string capability, string providerNodeId, string ip, int port, long now, out string error)
    {
        lock (gate) return EnsureOpen(out error) && NativeNodeProgramBus.PublishService(
            DatabasePath, capability, providerNodeId, ip, port, now, out error);
    }

    private bool EnsureOpen(out string error)
    {
        error = isOpen ? string.Empty : "program bus is not open";
        return isOpen;
    }

    public void Close()
    {
        lock (gate)
        {
            isOpen = false;
            DatabasePath = string.Empty;
        }
    }

    public void Dispose() => Close();
}

internal static class NativeNodeProgramBus
{
    private const string Library = "noo_chess_bridge";
    private const int BufferTooSmall = 1;
    private delegate int NativeCall(IntPtr output, UIntPtr size, out UIntPtr required);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_initialize_json")]
    private static extern int InitializeNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, IntPtr output, UIntPtr size, out UIntPtr required);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_publish_runtime_json")]
    private static extern int PublishRuntimeNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string key, [MarshalAs(UnmanagedType.LPUTF8Str)] string value, long now, IntPtr output, UIntPtr size, out UIntPtr required);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_publish_service_json")]
    private static extern int PublishServiceNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string capability, [MarshalAs(UnmanagedType.LPUTF8Str)] string provider, [MarshalAs(UnmanagedType.LPUTF8Str)] string ip, int port, long now, IntPtr output, UIntPtr size, out UIntPtr required);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_enqueue_inbound_json")]
    private static extern int EnqueueNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string id, [MarshalAs(UnmanagedType.LPUTF8Str)] string kind, [MarshalAs(UnmanagedType.LPUTF8Str)] string program, [MarshalAs(UnmanagedType.LPUTF8Str)] string command, [MarshalAs(UnmanagedType.LPUTF8Str)] string correlation, [MarshalAs(UnmanagedType.LPUTF8Str)] string peer, [MarshalAs(UnmanagedType.LPUTF8Str)] string game, [MarshalAs(UnmanagedType.LPUTF8Str)] string payload, long now, IntPtr output, UIntPtr size, out UIntPtr required);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_claim_outbound_json")]
    private static extern int ClaimNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string consumer, long now, IntPtr output, UIntPtr size, out UIntPtr required);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_complete_outbound_json")]
    private static extern int CompleteNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string id, long now, IntPtr output, UIntPtr size, out UIntPtr required);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "noo_chess_node_bus_fail_outbound_json")]
    private static extern int FailNative([MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string id, long now, [MarshalAs(UnmanagedType.LPUTF8Str)] string reason, IntPtr output, UIntPtr size, out UIntPtr required);

    public static bool Initialize(string path, out string error) => Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => InitializeNative(path,o,s,out r), out _, out error);
    public static bool PublishRuntime(string path, string key, string value, long now, out string error) => Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => PublishRuntimeNative(path,key,value,now,o,s,out r), out _, out error);
    public static bool PublishService(string path, string capability, string provider, string ip, int port, long now, out string error) => Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => PublishServiceNative(path,capability,provider,ip,port,now,o,s,out r), out _, out error);
    public static bool EnqueueInbound(string path, ProgramWireMessage m, string peer, long now, out string error) => Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => EnqueueNative(path,m.MessageId,m.Kind,m.ProgramId,m.Command,m.CorrelationId,peer,m.GameId,m.Payload,now,o,s,out r), out _, out error);
    public static bool CompleteOutbound(string path, string id, long now, out string error) => Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => CompleteNative(path,id,now,o,s,out r), out _, out error);
    public static bool FailOutbound(string path, string id, long now, string reason, out string error) => Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => FailNative(path,id,now,reason,o,s,out r), out _, out error);

    public static ProgramOutboundMessage? ClaimOutbound(string path, string consumer, long now, out string error)
    {
        if (!Invoke((IntPtr o, UIntPtr s, out UIntPtr r) => ClaimNative(path,consumer,now,o,s,out r), out var json, out error)) return null;
        using var document = JsonDocument.Parse(json);
        var root = document.RootElement;
        if (!root.TryGetProperty("has_message", out var has) || !has.GetBoolean()) return null;
        string Get(string name) => root.TryGetProperty(name, out var value) ? value.GetString() ?? string.Empty : string.Empty;
        return new ProgramOutboundMessage(new ProgramWireMessage(Get("message_id"), Get("program_id"),
            Get("command"), Get("kind"), Get("correlation_id"), Get("game_id"), Get("payload")),
            Get("peer_node_id"));
    }

    private static bool Invoke(NativeCall call, out string json, out string error)
    {
        json = string.Empty;
        error = string.Empty;
        try
        {
            var first = call(IntPtr.Zero, UIntPtr.Zero, out var required);
            var length = checked((int)required.ToUInt64());
            if (first != BufferTooSmall || length <= 1) { error = $"native bus sizing failed ({first})"; return false; }
            var buffer = Marshal.AllocHGlobal(length);
            try
            {
                var result = call(buffer, (UIntPtr)(uint)length, out required);
                if (result != 0) { error = $"native bus call failed ({result})"; return false; }
                json = Marshal.PtrToStringUTF8(buffer) ?? string.Empty;
            }
            finally { Marshal.FreeHGlobal(buffer); }
            using var document = JsonDocument.Parse(json);
            if (!document.RootElement.TryGetProperty("ok", out var ok) || !ok.GetBoolean())
            {
                error = document.RootElement.TryGetProperty("error", out var value) ? value.GetString() ?? "native bus error" : "native bus error";
                return false;
            }
            return true;
        }
        catch (Exception exception) { error = exception.Message; return false; }
    }
}
