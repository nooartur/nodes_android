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

Console.WriteLine("All Android service lookup protocol tests passed");
