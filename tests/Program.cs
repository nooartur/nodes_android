using nodes_android;

static void Check(bool condition, string message)
{
    if (!condition) throw new InvalidOperationException(message);
}

var request = new ServiceLookupRequest(
    "0123456789abcdef",
    "0123456789abcdef0123456789abcdef",
    "chess-arbiter/v1",
    123456);
Check(ServiceLookupProtocol.TryParseRequest(request.Serialize(), out var parsedRequest),
    "valid request rejected");
Check(parsedRequest == request, "request round trip differs");
Check(!ServiceLookupProtocol.IsValidCapability("chess arbiter"), "space accepted");
Check(!ServiceLookupProtocol.IsValidCapability("chess-arbiter/v1\nfound=1"), "newline accepted");

var response = new ServiceLookupResponse(
    request.QueryId,
    request.OriginNodeId,
    "11111111111111111111111111111111",
    request.Capability,
    true,
    "22222222222222222222222222222222",
    "203.0.113.10",
    40127,
    123456);
Check(ServiceLookupProtocol.TryParseResponse(response.Serialize(), out var parsedResponse),
    "valid response rejected");
Check(parsedResponse == response, "response round trip differs");
Check(!ServiceLookupProtocol.TryParseResponse(
    response.Serialize().Replace("port=40127", "port=70000", StringComparison.Ordinal), out _),
    "invalid port accepted");

var programMessage = new ProgramWireMessage(
    "chess-test-001", "chess", "move", "request", "correlation-1", "game-1", "2.Qd1\nПривет");
Check(ProgramWireProtocol.TrySerialize(programMessage, out var wire, out var wireError), wireError);
Check(ProgramWireProtocol.TryParse(wire, out var parsedProgramMessage, out var parseError), parseError);
Check(parsedProgramMessage == programMessage, "program wire round trip differs");
var payloadSize = System.Text.Encoding.UTF8.GetByteCount(programMessage.Payload);
Check(!ProgramWireProtocol.TryParse(wire.Replace($"payload_size={payloadSize}", "payload_size=1", StringComparison.Ordinal),
    out _, out _), "invalid program payload size accepted");

var temporaryBus = Path.Combine(Path.GetTempPath(), "nodes-android-program-bus-" + Guid.NewGuid().ToString("N") + ".sqlite");
using (var bus = new NodeProgramBus())
{
    Check(bus.Open(temporaryBus, out var openError), openError);
    Check(bus.PublishRuntimeValue("local-node-id", request.OriginNodeId, 123456, out var runtimeError), runtimeError);
    Check(bus.PublishService("chess-arbiter/v1", response.ProviderNodeId, response.Ip, response.Port, 123456,
        out var serviceError), serviceError);
    Check(bus.EnqueueInbound(programMessage, response.ProviderNodeId, 123456, out var inboundError), inboundError);
}
File.Delete(temporaryBus);
File.Delete(temporaryBus + "-wal");
File.Delete(temporaryBus + "-shm");

Console.WriteLine("All Android service lookup and program bus tests passed");
