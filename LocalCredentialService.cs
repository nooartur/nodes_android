using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace nodes_android;

internal enum NodeLockState
{
    Disabled,
    Locked,
    Unlocking,
    Unlocked
}

internal sealed record LocalCredentialResult(bool Success, string Message, TimeSpan RetryAfter = default);

internal sealed class LocalCredentialRecord
{
    [JsonPropertyName("version")] public int Version { get; set; } = 2;
    [JsonPropertyName("algorithm")] public string Algorithm { get; set; } = "PBKDF2-SHA256";
    [JsonPropertyName("iterations")] public int Iterations { get; set; } = LocalCredentialService.DefaultIterations;
    [JsonPropertyName("node_id")] public string NodeId { get; set; } = string.Empty;
    [JsonPropertyName("salt")] public string Salt { get; set; } = string.Empty;
    [JsonPropertyName("verifier")] public string Verifier { get; set; } = string.Empty;
    [JsonPropertyName("failed_attempts")] public int FailedAttempts { get; set; }
    [JsonPropertyName("retry_after")] public long RetryAfter { get; set; }
}

internal static class LocalCredentialService
{
    internal const int DefaultIterations = 600_000;
    private const int SaltSize = 16;
    private const int VerifierSize = 32;
    private const string FileName = "local_credential.json";
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private static readonly object StateGate = new();
    private static NodeLockState state = LoadInitialState();

    public static NodeLockState State
    {
        get { lock (StateGate) return state; }
    }

    public static bool IsUnlocked => State is NodeLockState.Disabled or NodeLockState.Unlocked;

    public static TimeSpan RetryAfter
    {
        get
        {
            try
            {
                var record = ReadRecord();
                var remaining = DateTimeOffset.FromUnixTimeSeconds(record.RetryAfter) - DateTimeOffset.UtcNow;
                return remaining > TimeSpan.Zero ? remaining : TimeSpan.Zero;
            }
            catch (Exception)
            {
                // A missing identity with an orphaned credential is a recovery
                // state, not an application-fatal error. The lock page remains
                // available so the user can restore a backup or clear app data.
                return TimeSpan.Zero;
            }
        }
    }

    public static async Task<LocalCredentialResult> UnlockAsync(
        string credential,
        CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            var record = ReadRecord();

            var retry = RemainingDelay(record);
            if (retry > TimeSpan.Zero)
                return new LocalCredentialResult(false, "Try again later", retry);

            SetState(NodeLockState.Unlocking);
            var valid = Verify(credential, record);
            if (valid)
            {
                record.FailedAttempts = 0;
                record.RetryAfter = 0;
                WriteRecord(record);
                SetState(NodeLockState.Unlocked);
                return new LocalCredentialResult(true, "Node unlocked");
            }

            record.FailedAttempts = checked(record.FailedAttempts + 1);
            var seconds = DelaySeconds(record.FailedAttempts);
            record.RetryAfter = DateTimeOffset.UtcNow.AddSeconds(seconds).ToUnixTimeSeconds();
            WriteRecord(record);
            SetState(NodeLockState.Locked);
            return new LocalCredentialResult(false, "Invalid credential", TimeSpan.FromSeconds(seconds));
        }
        catch
        {
            SetState(NodeLockState.Locked);
            throw;
        }
        finally
        {
            Gate.Release();
        }
    }

    public static async Task<LocalCredentialResult> ChangeAsync(
        string currentCredential,
        string newCredential,
        CancellationToken cancellationToken = default)
    {
        if (!IsUnlocked)
            return new LocalCredentialResult(false, "Node is locked");

        await Gate.WaitAsync(cancellationToken);
        try
        {
            var current = ReadRecord();
            var retry = RemainingDelay(current);
            if (retry > TimeSpan.Zero)
                return new LocalCredentialResult(false, "Try again later", retry);

            if (!Verify(currentCredential, current))
            {
                current.FailedAttempts = checked(current.FailedAttempts + 1);
                var seconds = DelaySeconds(current.FailedAttempts);
                current.RetryAfter = DateTimeOffset.UtcNow.AddSeconds(seconds).ToUnixTimeSeconds();
                WriteRecord(current);
                return new LocalCredentialResult(false, "Current credential is invalid", TimeSpan.FromSeconds(seconds));
            }

            var salt = RandomNumberGenerator.GetBytes(SaltSize);
            var nodeId = ReadNodeId();
            var verifier = Derive(nodeId, newCredential, salt, DefaultIterations);
            WriteRecord(new LocalCredentialRecord
            {
                NodeId = nodeId,
                Salt = Convert.ToBase64String(salt),
                Verifier = Convert.ToBase64String(verifier)
            });
            CryptographicOperations.ZeroMemory(verifier);
            SetState(newCredential.Length == 0 ? NodeLockState.Disabled : NodeLockState.Unlocked);
            return new LocalCredentialResult(true, newCredential.Length == 0
                ? "Local protection disabled"
                : "Local credential saved");
        }
        finally
        {
            Gate.Release();
        }
    }

    public static void Lock()
    {
        SetState(LoadInitialState());
    }

    public static LocalCredentialResult RequireUnlocked()
    {
        return IsUnlocked
            ? new LocalCredentialResult(true, string.Empty)
            : new LocalCredentialResult(false, "Node is locked", RetryAfter);
    }

    internal static long DelaySeconds(int failedAttempts)
    {
        if (failedAttempts <= 0) return 0;
        // 2^N exactly while it fits in the persisted Unix timestamp range.
        return 1L << Math.Min(failedAttempts, 30);
    }

    internal static void ReloadFromStorage()
    {
        SetState(LoadInitialState());
    }

    private static NodeLockState LoadInitialState()
    {
        Directory.CreateDirectory(FileSystem.AppDataDirectory);
        if (!File.Exists(IdentityPath))
        {
            if (File.Exists(CredentialPath)) return NodeLockState.Locked;
            CreateIdentityAndEmptyCredential();
        }

        // An existing identity without its mandatory credential record is damage or tampering.
        // Never reinterpret it as an empty credential.
        if (!File.Exists(CredentialPath)) return NodeLockState.Locked;

        try
        {
            var record = ReadRecord();
            return Verify(string.Empty, record) ? NodeLockState.Disabled : NodeLockState.Locked;
        }
        catch
        {
            return NodeLockState.Locked;
        }
    }

    private static string CredentialPath => Path.Combine(FileSystem.AppDataDirectory, FileName);
    private static string IdentityPath => Path.Combine(FileSystem.AppDataDirectory, "identity.dat");

    private static LocalCredentialRecord ReadRecord()
    {
        if (!File.Exists(CredentialPath))
            throw new InvalidDataException("Local credential record is missing");
        var record = JsonSerializer.Deserialize<LocalCredentialRecord>(File.ReadAllText(CredentialPath));
        if (record is null || record.Version != 2 || record.Algorithm != "PBKDF2-SHA256" ||
            record.Iterations < 100_000 || record.NodeId != ReadNodeId() ||
            record.Salt.Length == 0 || record.Verifier.Length == 0)
            throw new InvalidDataException("Local credential record is invalid");
        return record;
    }

    private static bool Verify(string credential, LocalCredentialRecord record)
    {
        var salt = Convert.FromBase64String(record.Salt);
        var expected = Convert.FromBase64String(record.Verifier);
        var actual = Derive(record.NodeId, credential, salt, record.Iterations);
        try { return CryptographicOperations.FixedTimeEquals(actual, expected); }
        finally
        {
            CryptographicOperations.ZeroMemory(actual);
            CryptographicOperations.ZeroMemory(expected);
        }
    }

    private static byte[] Derive(string nodeId, string credential, byte[] salt, int iterations)
    {
        var input = $"2p2-local-credential-v2\0{nodeId}\0{credential}";
        return Rfc2898DeriveBytes.Pbkdf2(input, salt, iterations, HashAlgorithmName.SHA256, VerifierSize);
    }

    private static string ReadNodeId()
    {
        if (!File.Exists(IdentityPath)) throw new InvalidDataException("Node identity is missing");
        var nodeId = File.ReadAllText(IdentityPath).Trim();
        if (nodeId.Length != 32 || !nodeId.All(Uri.IsHexDigit))
            throw new InvalidDataException("Node identity is invalid");
        return nodeId.ToLowerInvariant();
    }

    private static void CreateIdentityAndEmptyCredential()
    {
        var nodeId = Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();
        File.WriteAllText(IdentityPath, nodeId);
        var salt = RandomNumberGenerator.GetBytes(SaltSize);
        var verifier = Derive(nodeId, string.Empty, salt, DefaultIterations);
        try
        {
            WriteRecord(new LocalCredentialRecord
            {
                NodeId = nodeId,
                Salt = Convert.ToBase64String(salt),
                Verifier = Convert.ToBase64String(verifier)
            });
        }
        finally
        {
            CryptographicOperations.ZeroMemory(verifier);
        }
    }

    private static TimeSpan RemainingDelay(LocalCredentialRecord record)
    {
        var remaining = DateTimeOffset.FromUnixTimeSeconds(record.RetryAfter) - DateTimeOffset.UtcNow;
        return remaining > TimeSpan.Zero ? remaining : TimeSpan.Zero;
    }

    private static void WriteRecord(LocalCredentialRecord record)
    {
        Directory.CreateDirectory(FileSystem.AppDataDirectory);
        var path = CredentialPath;
        var temporary = path + ".tmp";
        File.WriteAllText(temporary, JsonSerializer.Serialize(record));
        File.Move(temporary, path, overwrite: true);
    }

    private static void SetState(NodeLockState value)
    {
        lock (StateGate) state = value;
    }
}
