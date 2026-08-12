using System.Text.Json.Serialization;

namespace nodes_android;

internal sealed class ChessArenaSnapshot
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("games")] public List<ChessArenaGame> Games { get; init; } = [];
    [JsonPropertyName("offers")] public List<ChessArenaOffer> Offers { get; init; } = [];
}

internal sealed class ChessArenaGame
{
    [JsonPropertyName("game_id")] public string GameId { get; init; } = string.Empty;
    [JsonPropertyName("white_node_id")] public string WhiteNodeId { get; init; } = string.Empty;
    [JsonPropertyName("black_node_id")] public string BlackNodeId { get; init; } = string.Empty;
    [JsonPropertyName("white_login")] public string WhiteLogin { get; init; } = string.Empty;
    [JsonPropertyName("white_ffg")] public double WhiteFfg { get; init; }
    [JsonPropertyName("black_login")] public string BlackLogin { get; init; } = string.Empty;
    [JsonPropertyName("black_ffg")] public double BlackFfg { get; init; }
    [JsonPropertyName("arbiter_node_id")] public string ArbiterNodeId { get; init; } = string.Empty;
    [JsonPropertyName("local_role")] public string LocalRole { get; init; } = string.Empty;
    [JsonPropertyName("phase")] public string Phase { get; init; } = string.Empty;
    [JsonPropertyName("side_to_move")] public string SideToMove { get; init; } = string.Empty;
    [JsonPropertyName("sequence")] public ulong Sequence { get; init; }
    [JsonPropertyName("result")] public string Result { get; init; } = string.Empty;
    [JsonPropertyName("initial_time_ms")] public long InitialTimeMs { get; init; }
    [JsonPropertyName("increment_ms")] public long IncrementMs { get; init; }
}

internal sealed class ChessPlayerProfile
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("found")] public bool Found { get; init; }
    [JsonPropertyName("node_id")] public string NodeId { get; init; } = string.Empty;
    [JsonPropertyName("login")] public string Login { get; init; } = string.Empty;
    [JsonPropertyName("email")] public string Email { get; init; } = string.Empty;
    [JsonPropertyName("full_name")] public string FullName { get; init; } = string.Empty;
    [JsonPropertyName("country")] public string Country { get; init; } = string.Empty;
    [JsonPropertyName("city")] public string City { get; init; } = string.Empty;
    [JsonPropertyName("address")] public string Address { get; init; } = string.Empty;
    [JsonPropertyName("phone")] public string Phone { get; init; } = string.Empty;
    [JsonPropertyName("fax")] public string Fax { get; init; } = string.Empty;
    [JsonPropertyName("fide_rating")] public string FideRating { get; init; } = string.Empty;
    [JsonPropertyName("fide_id")] public string FideId { get; init; } = string.Empty;
    [JsonPropertyName("ffg")] public double Ffg { get; init; }
    [JsonPropertyName("revision")] public long Revision { get; init; }
}

internal sealed class ChessArchiveSnapshot
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("games")] public List<ChessArchivedGame> Games { get; init; } = [];
    public int Offset { get; init; }
    public bool HasMore { get; init; }
}

internal sealed class ChessArchivedGame
{
    [JsonPropertyName("game_id")] public string GameId { get; init; } = string.Empty;
    [JsonPropertyName("white_node_id")] public string WhiteNodeId { get; init; } = string.Empty;
    [JsonPropertyName("black_node_id")] public string BlackNodeId { get; init; } = string.Empty;
    [JsonPropertyName("variant")] public string Variant { get; init; } = string.Empty;
    [JsonPropertyName("result")] public string Result { get; init; } = string.Empty;
    [JsonPropertyName("termination_reason")] public string TerminationReason { get; init; } = string.Empty;
    [JsonPropertyName("sequence")] public ulong Sequence { get; init; }
    [JsonPropertyName("initial_time_ms")] public long InitialTimeMs { get; init; }
    [JsonPropertyName("increment_ms")] public long IncrementMs { get; init; }
    [JsonPropertyName("finished_at")] public long FinishedAt { get; init; }
}

internal sealed class ChessArenaOffer
{
    [JsonPropertyName("offer_id")] public string OfferId { get; init; } = string.Empty;
    [JsonPropertyName("creator_node_id")] public string CreatorNodeId { get; init; } = string.Empty;
    [JsonPropertyName("creator_login")] public string CreatorLogin { get; init; } = string.Empty;
    [JsonPropertyName("creator_ffg")] public double CreatorFfg { get; init; }
    [JsonPropertyName("variant")] public string Variant { get; init; } = string.Empty;
    [JsonPropertyName("base_time_ms")] public long BaseTimeMs { get; init; }
    [JsonPropertyName("increment_ms")] public long IncrementMs { get; init; }
    [JsonPropertyName("stake_coins")] public int StakeCoins { get; init; }
}

internal sealed class ChessGameSnapshot
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("game_id")] public string GameId { get; init; } = string.Empty;
    [JsonPropertyName("variant")] public string Variant { get; init; } = string.Empty;
    [JsonPropertyName("white_node_id")] public string WhiteNodeId { get; init; } = string.Empty;
    [JsonPropertyName("black_node_id")] public string BlackNodeId { get; init; } = string.Empty;
    [JsonPropertyName("white_login")] public string WhiteLogin { get; init; } = string.Empty;
    [JsonPropertyName("white_ffg")] public double WhiteFfg { get; init; }
    [JsonPropertyName("black_login")] public string BlackLogin { get; init; } = string.Empty;
    [JsonPropertyName("black_ffg")] public double BlackFfg { get; init; }
    [JsonPropertyName("local_role")] public string LocalRole { get; init; } = string.Empty;
    [JsonPropertyName("phase")] public string Phase { get; init; } = string.Empty;
    [JsonPropertyName("side_to_move")] public string SideToMove { get; init; } = string.Empty;
    [JsonPropertyName("sequence")] public ulong Sequence { get; init; }
    [JsonPropertyName("result")] public string Result { get; init; } = string.Empty;
    [JsonPropertyName("white_time_ms")] public long WhiteTimeMs { get; init; }
    [JsonPropertyName("black_time_ms")] public long BlackTimeMs { get; init; }
    [JsonPropertyName("pending_draw_offer")] public string PendingDrawOffer { get; init; } = string.Empty;
    [JsonPropertyName("draw_offer_right")] public string DrawOfferRight { get; init; } = string.Empty;
    [JsonPropertyName("white_clock_started")] public bool WhiteClockStarted { get; init; }
    [JsonPropertyName("black_clock_started")] public bool BlackClockStarted { get; init; }
    [JsonPropertyName("journal")] public string Journal { get; init; } = string.Empty;
    [JsonPropertyName("last_square")] public string LastSquare { get; init; } = string.Empty;
    [JsonPropertyName("pieces")] public List<ChessBoardPiece> Pieces { get; init; } = [];
    [JsonPropertyName("remaining")] public Dictionary<string, Dictionary<string, int>> Remaining { get; init; } =
        new(StringComparer.OrdinalIgnoreCase);
}

internal sealed class ChessBoardPiece
{
    [JsonPropertyName("square")] public string Square { get; init; } = string.Empty;
    [JsonPropertyName("color")] public string Color { get; init; } = string.Empty;
    [JsonPropertyName("piece")] public string Piece { get; init; } = string.Empty;
}

internal sealed class ChessCommandResult
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("offer_id")] public string OfferId { get; init; } = string.Empty;
    [JsonPropertyName("message_id")] public string MessageId { get; init; } = string.Empty;
    [JsonPropertyName("queued")] public int Queued { get; init; }
}

internal sealed class ChessRuntimeSnapshot
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("local_node_id")] public string LocalNodeId { get; init; } = string.Empty;
    [JsonPropertyName("arbiters")] public List<ChessArbiterService> Arbiters { get; init; } = [];
}

internal sealed class ChessArbiterService
{
    [JsonPropertyName("node_id")] public string NodeId { get; init; } = string.Empty;
}

internal sealed class ChessArenaRequestResult
{
    public ChessRuntimeSnapshot Runtime { get; init; } = new();
    public ChessCommandResult Offers { get; init; } = new();
    public ChessCommandResult LiveGames { get; init; } = new();
    public int Queued => Offers.Queued + LiveGames.Queued;
}

internal sealed class ChessPumpResult
{
    [JsonPropertyName("ok")] public bool Ok { get; init; }
    [JsonPropertyName("error")] public string Error { get; init; } = string.Empty;
    [JsonPropertyName("processed")] public bool Processed { get; init; }
    [JsonPropertyName("kind")] public string Kind { get; init; } = string.Empty;
    [JsonPropertyName("game_id")] public string GameId { get; init; } = string.Empty;
    [JsonPropertyName("accepted")] public bool Accepted { get; init; }
    [JsonPropertyName("message")] public string Message { get; init; } = string.Empty;
    [JsonPropertyName("sequence")] public ulong Sequence { get; init; }
    [JsonPropertyName("event_id")] public string EventId { get; init; } = string.Empty;
    [JsonPropertyName("correlation_id")] public string CorrelationId { get; init; } = string.Empty;
    [JsonPropertyName("peer_node_id")] public string PeerNodeId { get; init; } = string.Empty;
}
