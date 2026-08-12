using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace nodes_android;

internal static class NooChessNative
{
    private const string LibraryName = "noo_chess_bridge";
    private const int BufferTooSmall = 1;
    private static readonly JsonSerializerOptions JsonOptions = new() { PropertyNameCaseInsensitive = true };

    private delegate int JsonCall(IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_bridge_version")]
    private static extern IntPtr BridgeVersion();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_list_games_json")]
    private static extern int ListGamesJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_read_game_json")]
    private static extern int ReadGameJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_read_game_at_json")]
    private static extern int ReadGameAtJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        ulong sequence,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_list_archive_json")]
    private static extern int ListArchiveJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string white,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string black,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string ruleset,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_replica_pump_once_json")]
    private static extern int ReplicaPumpJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_offer_json")]
    private static extern int QueueOfferJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string variant,
        int baseMinutes, int incrementSeconds, int stakeCoins,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_offer_accept_json")]
    private static extern int QueueOfferAcceptJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string offerId,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_offer_withdraw_json")]
    private static extern int QueueOfferWithdrawJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string offerId,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_offer_lists_json")]
    private static extern int QueueOfferListsJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_live_game_lists_json")]
    private static extern int QueueLiveGameListsJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_read_runtime_json")]
    private static extern int ReadRuntimeJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_read_player_profile_json")]
    private static extern int ReadPlayerProfileJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string nodeId,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_save_player_profile_json")]
    private static extern int SavePlayerProfileJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string login,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string email,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string fullName,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string country,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string city,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string address,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string phone,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string fax,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string fideRating,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string fideId,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_publish_player_profile_json")]
    private static extern int PublishPlayerProfileJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_archive_list_json")]
    private static extern int QueueArchiveListJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string arbiterNodeId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string white,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string black,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string ruleset,
        UIntPtr offset,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_archive_game_json")]
    private static extern int QueueArchiveGameJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string arbiterNodeId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_placement_json")]
    private static extern int QueuePlacementJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string piece,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string square,
        int offerDraw,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_move_json")]
    private static extern int QueueMoveJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string source,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string target,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string piece,
        int offerDraw,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_action_json")]
    private static extern int QueueActionJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string action,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        EntryPoint = "noo_chess_queue_game_chat_json")]
    private static extern int QueueGameChatJson(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string databasePath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string programBusPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string gameId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string text,
        IntPtr output, UIntPtr outputSize, out UIntPtr requiredSize);

    public static string Status(string programBusPath)
    {
        try
        {
            var pointer = BridgeVersion();
            var version = pointer == IntPtr.Zero ? string.Empty : Marshal.PtrToStringUTF8(pointer);
            return string.IsNullOrWhiteSpace(version)
                ? "Noo Chess native bridge loaded, but returned no version"
                : $"Noo Chess native {version}; program-bus={programBusPath}";
        }
        catch (DllNotFoundException ex) { return $"Noo Chess native library not found: {ex.Message}"; }
        catch (EntryPointNotFoundException ex) { return $"Noo Chess native bridge is incompatible: {ex.Message}"; }
        catch (BadImageFormatException ex) { return $"Noo Chess native ABI mismatch: {ex.Message}"; }
    }

    public static ChessArenaSnapshot ListGames(string databasePath) =>
        Parse<ChessArenaSnapshot>(Call((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ListGamesJson(databasePath, output, size, out required)));

    public static ChessGameSnapshot ReadGame(string databasePath, string gameId) =>
        Parse<ChessGameSnapshot>(Call((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ReadGameJson(databasePath, gameId, output, size, out required)));

    public static ChessGameSnapshot ReadGameAt(string databasePath, string gameId, ulong sequence) =>
        Parse<ChessGameSnapshot>(Call((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ReadGameAtJson(databasePath, gameId, sequence, output, size, out required)));

    public static ChessArchiveSnapshot ListArchive(string databasePath,
        string white = "", string black = "", string ruleset = "") =>
        Parse<ChessArchiveSnapshot>(Call((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ListArchiveJson(databasePath, white, black, ruleset, output, size, out required)));

    public static ChessArchiveSnapshot ParseArchivePayload(string payload)
    {
        var lines = payload.Replace("\r", string.Empty)
            .Split('\n', StringSplitOptions.RemoveEmptyEntries);
        if (lines.Length == 0)
            return new ChessArchiveSnapshot { Ok = false, Error = "Empty archive response" };
        var offset = 0;
        var hasMore = false;
        var header = lines[0].Split('|');
        if (header.Length >= 3 && header[0] == "NOOCHESS-ARCHIVE-LIST/2")
        {
            _ = int.TryParse(header[1], out offset);
            hasMore = header[2] == "1";
        }
        else if (header[0] != "NOOCHESS-ARCHIVE-LIST/1")
            return new ChessArchiveSnapshot { Ok = false, Error = "Unknown archive response" };

        var games = new List<ChessArchivedGame>();
        foreach (var line in lines.Skip(1).Take(10))
        {
            var fields = line.Split('|');
            if (fields.Length < 10 ||
                !ulong.TryParse(fields[6], out var sequence) ||
                !long.TryParse(fields[7], out var initialMs) ||
                !long.TryParse(fields[8], out var incrementMs) ||
                !long.TryParse(fields[9], out var finishedAt))
                continue;
            games.Add(new ChessArchivedGame
            {
                GameId = fields[0], WhiteNodeId = fields[1], BlackNodeId = fields[2],
                Variant = fields[3], Result = fields[4], TerminationReason = fields[5],
                Sequence = sequence, InitialTimeMs = initialMs,
                IncrementMs = incrementMs, FinishedAt = finishedAt
            });
        }
        return new ChessArchiveSnapshot
        {
            Ok = true, Games = games, Offset = offset, HasMore = hasMore
        };
    }

    public static ChessPumpResult PumpOnce(string databasePath, string programBusPath) =>
        Parse<ChessPumpResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ReplicaPumpJson(databasePath, programBusPath, output, size, out required)));

    public static ChessCommandResult QueueOffer(string databasePath, string programBusPath,
        string variant, int baseMinutes, int incrementSeconds, int stakeCoins) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueOfferJson(databasePath, programBusPath, variant, baseMinutes,
                incrementSeconds, stakeCoins, output, size, out required)));

    public static ChessCommandResult AcceptOffer(string databasePath, string programBusPath, string offerId) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueOfferAcceptJson(databasePath, programBusPath, offerId, output, size, out required)));

    public static ChessCommandResult WithdrawOffer(string databasePath, string programBusPath, string offerId) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueOfferWithdrawJson(databasePath, programBusPath, offerId, output, size, out required)));

    public static ChessRuntimeSnapshot ReadRuntime(string programBusPath) =>
        Parse<ChessRuntimeSnapshot>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ReadRuntimeJson(programBusPath, output, size, out required)));

    public static ChessPlayerProfile ReadPlayerProfile(string databasePath, string nodeId) =>
        Parse<ChessPlayerProfile>(Call((IntPtr output, UIntPtr size, out UIntPtr required) =>
            ReadPlayerProfileJson(databasePath, nodeId, output, size, out required)));

    public static ChessPlayerProfile SavePlayerProfile(string databasePath, string programBusPath,
        ChessPlayerProfile profile) =>
        Parse<ChessPlayerProfile>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            SavePlayerProfileJson(databasePath, programBusPath, profile.Login, profile.Email,
                profile.FullName, profile.Country, profile.City, profile.Address, profile.Phone,
                profile.Fax, profile.FideRating, profile.FideId, output, size, out required)));

    public static ChessCommandResult PublishPlayerProfile(string databasePath, string programBusPath) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            PublishPlayerProfileJson(databasePath, programBusPath, output, size, out required)));

    public static ChessCommandResult RequestArchive(string programBusPath, string arbiterNodeId,
        string white, string black, string ruleset, int offset) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueArchiveListJson(programBusPath, arbiterNodeId, white, black, ruleset,
                (UIntPtr)(uint)Math.Max(0, offset), output, size, out required)));

    public static ChessCommandResult RequestArchivedGame(string programBusPath,
        string arbiterNodeId, string gameId) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueArchiveGameJson(programBusPath, arbiterNodeId, gameId, output, size, out required)));

    public static ChessCommandResult QueuePlacement(string databasePath, string programBusPath,
        string gameId, string piece, string square, bool offerDraw = false) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueuePlacementJson(databasePath, programBusPath, gameId, piece, square,
                offerDraw ? 1 : 0, output, size, out required)));

    public static ChessCommandResult QueueMove(string databasePath, string programBusPath,
        string gameId, string source, string target, string piece, bool offerDraw = false) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueMoveJson(databasePath, programBusPath, gameId, source, target, piece,
                offerDraw ? 1 : 0, output, size, out required)));

    public static ChessCommandResult QueueAction(string databasePath, string programBusPath,
        string gameId, string action) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueActionJson(databasePath, programBusPath, gameId, action,
                output, size, out required)));

    public static ChessCommandResult SendGameChat(string databasePath, string programBusPath,
        string gameId, string message) =>
        Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueGameChatJson(databasePath, programBusPath, gameId, message,
                output, size, out required)));

    public static ChessArenaRequestResult RequestArenaLists(string programBusPath)
    {
        var runtime = ReadRuntime(programBusPath);
        if (!runtime.Ok || runtime.Arbiters.Count == 0)
            return new ChessArenaRequestResult { Runtime = runtime };

        var offers = Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueOfferListsJson(programBusPath, output, size, out required)));
        var liveGames = Parse<ChessCommandResult>(BusCall((IntPtr output, UIntPtr size, out UIntPtr required) =>
            QueueLiveGameListsJson(programBusPath, output, size, out required)));
        return new ChessArenaRequestResult { Runtime = runtime, Offers = offers, LiveGames = liveGames };
    }

    private static string Call(JsonCall call)
    {
        var first = call(IntPtr.Zero, UIntPtr.Zero, out var required);
        var length = checked((int)required.ToUInt64());
        if (first != BufferTooSmall || length <= 1)
            throw new InvalidOperationException($"Noo Chess bridge size request failed ({first}, {length}).");

        var buffer = Marshal.AllocHGlobal(length);
        try
        {
            var result = call(buffer, (UIntPtr)(uint)length, out required);
            if (result != 0)
                throw new InvalidOperationException($"Noo Chess bridge call failed ({result}).");
            // The second native call may return a shorter JSON document than
            // the sizing call (arena state can change concurrently). Reading
            // the whole allocated block would therefore include the C string
            // terminator and stale bytes, which System.Text.Json correctly
            // rejects as a second value. A bridge result is a UTF-8 C string:
            // stop at its first zero byte.
            return Marshal.PtrToStringUTF8(buffer) ?? string.Empty;
        }
        finally { Marshal.FreeHGlobal(buffer); }
    }

    private static string BusCall(JsonCall call) =>
        AndroidNodeTransport.WithChessProgramBusAccess(() => Call(call));

    private static T Parse<T>(string json) where T : new() =>
        JsonSerializer.Deserialize<T>(json, JsonOptions) ?? new T();
}
