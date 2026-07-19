using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace nodes_android;

internal sealed record StagedAttachment(string Name, string Path, long Size);

internal sealed class MailObject
{
    [JsonPropertyName("kind")] public string Kind { get; set; } = string.Empty;
    [JsonPropertyName("name")] public string Name { get; set; } = string.Empty;
    [JsonPropertyName("hash")] public string Hash { get; set; } = string.Empty;
    [JsonPropertyName("size")] public long Size { get; set; }
    [JsonPropertyName("encoding")] public string Encoding { get; set; } = string.Empty;
    [JsonPropertyName("value")] public string Value { get; set; } = string.Empty;
}

internal sealed class MailMessage
{
    [JsonPropertyName("type")] public string Type { get; set; } = "MAIL";
    [JsonPropertyName("id")] public string Id { get; set; } = string.Empty;
    [JsonPropertyName("from")] public string From { get; set; } = string.Empty;
    [JsonPropertyName("to")] public string To { get; set; } = string.Empty;
    [JsonPropertyName("created")] public long Created { get; set; }
    [JsonPropertyName("ttl")] public int Ttl { get; set; } = 20;
    [JsonPropertyName("attempts")] public int Attempts { get; set; }
    [JsonPropertyName("last_attempt")] public long LastAttempt { get; set; }
    [JsonPropertyName("subject")] public string Subject { get; set; } = string.Empty;
    [JsonPropertyName("body")] public string Body { get; set; } = string.Empty;
    [JsonPropertyName("attachments")] public List<MailObject> Attachments { get; set; } = new();
}

internal sealed class MailReceipt
{
    [JsonPropertyName("type")] public string Type { get; set; } = "MAIL_RECEIPT";
    [JsonPropertyName("id")] public string Id { get; set; } = string.Empty;
    [JsonPropertyName("mail_id")] public string MailId { get; set; } = string.Empty;
    [JsonPropertyName("from")] public string From { get; set; } = string.Empty;
    [JsonPropertyName("to")] public string To { get; set; } = string.Empty;
    [JsonPropertyName("created")] public long Created { get; set; }
    [JsonPropertyName("status")] public string Status { get; set; } = string.Empty;
}

internal sealed record MailListEntry(
    string Id,
    string Folder,
    long Created,
    string From,
    string To,
    string Subject,
    string Preview,
    bool IsReceipt)
{
    public string Display => IsReceipt
        ? $"{Id} | {Preview}"
        : $"{Id} | {(Folder == "inbox" ? From : To)} | {Preview}";
}

internal static class MailStore
{
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping
    };
    private static readonly string[] Folders = { "inbox", "outbox", "sent", "receipts", "relay" };

    public static async Task<MailMessage> CreateOutboxAsync(
        string from,
        string to,
        string body,
        string subject,
        StagedAttachment? attachment,
        string link,
        CancellationToken cancellationToken = default)
    {
        var mail = new MailMessage
        {
            Id = $"mail_{Now()}_{Random.Shared.NextInt64():x16}_{SafeId(from)}_{SafeId(to)}",
            From = from,
            To = to,
            Created = Now(),
            Subject = subject,
            Body = body,
            Ttl = 20
        };

        if (attachment is not null)
        {
            var bytes = await File.ReadAllBytesAsync(attachment.Path, cancellationToken);
            mail.Attachments.Add(new MailObject
            {
                Kind = "file",
                Name = attachment.Name,
                Hash = attachment.Name + "_" + bytes.LongLength,
                Size = bytes.LongLength,
                Encoding = "base64",
                Value = Convert.ToBase64String(bytes)
            });
        }

        if (!string.IsNullOrWhiteSpace(link))
        {
            mail.Attachments.Add(new MailObject { Kind = "link", Name = link.Trim(), Value = link.Trim() });
        }

        await SaveMailAsync("outbox", mail, cancellationToken);
        return mail;
    }

    public static string Serialize(MailMessage mail) => JsonSerializer.Serialize(mail, JsonOptions);
    public static string Serialize(MailReceipt receipt) => JsonSerializer.Serialize(receipt, JsonOptions);
    public static MailMessage? ParseMail(string json) => JsonSerializer.Deserialize<MailMessage>(json, JsonOptions);
    public static MailReceipt? ParseReceipt(string json) => JsonSerializer.Deserialize<MailReceipt>(json, JsonOptions);

    public static async Task<bool> SaveIncomingAsync(MailMessage mail, CancellationToken cancellationToken = default)
    {
        EnsureTree();
        foreach (var item in mail.Attachments.Where(item =>
                     item.Kind == "file" && item.Encoding == "base64" && item.Value.Length > 0))
        {
            try
            {
                var bytes = Convert.FromBase64String(item.Value);
                var name = SafeFileName(string.IsNullOrWhiteSpace(item.Name) ? item.Hash : item.Name);
                var path = Path.Combine(Root, "files", name);
                if (File.Exists(path))
                {
                    path = Path.Combine(Root, "files", SafeFileName(mail.Id) + "_" + name);
                }

                await File.WriteAllBytesAsync(path, bytes, cancellationToken);
                item.Value = path;
                item.Encoding = "local_path";
                item.Size = bytes.LongLength;
            }
            catch (FormatException)
            {
                NodeState.AppendEvent($"MAIL_FILES_SAVE_PARTIAL {mail.Id}");
            }
        }

        await SaveMailAsync("inbox", mail, cancellationToken);
        return true;
    }

    public static Task SaveRelayAsync(MailMessage mail, CancellationToken cancellationToken = default) =>
        SaveMailAsync("relay", mail, cancellationToken);

    public static async Task<MailReceipt> CreateReceiptAsync(
        MailMessage mail,
        string receiverNodeId,
        string status,
        CancellationToken cancellationToken = default)
    {
        var receipt = new MailReceipt
        {
            Id = "receipt_" + mail.Id,
            MailId = mail.Id,
            From = receiverNodeId,
            To = mail.From,
            Created = Now(),
            Status = status
        };
        await SaveReceiptAsync(receipt, cancellationToken);
        return receipt;
    }

    public static Task SaveReceiptAsync(MailReceipt receipt, CancellationToken cancellationToken = default) =>
        WriteJsonAsync(PathFor("receipts", receipt.Id), Serialize(receipt), cancellationToken);

    public static async Task MoveToSentAsync(string mailId)
    {
        await Gate.WaitAsync();
        try
        {
            EnsureTree();
            var source = PathFor("outbox", mailId);
            if (File.Exists(source))
            {
                File.Move(source, PathFor("sent", mailId), overwrite: true);
            }
        }
        finally
        {
            Gate.Release();
        }
    }

    public static async Task UpdateOutboxAsync(MailMessage mail, CancellationToken cancellationToken = default) =>
        await SaveMailAsync("outbox", mail, cancellationToken);

    public static IReadOnlyList<MailListEntry> List(string folder)
    {
        EnsureTree();
        if (!Folders.Contains(folder, StringComparer.Ordinal))
        {
            return Array.Empty<MailListEntry>();
        }

        if (folder == "receipts")
        {
            return Directory.GetFiles(Folder(folder), "*.json").Select(File.ReadAllText)
                .Select(ParseReceipt).Where(item => item is not null)
                .Select(item => new MailListEntry(item!.Id, folder, item.Created, item.From, item.To,
                    item.MailId, item.Status, true))
                .OrderByDescending(item => item.Created).ToList();
        }

        return Directory.GetFiles(Folder(folder), "*.json").Select(File.ReadAllText)
            .Select(ParseMail).Where(item => item is not null)
            .Select(item => new MailListEntry(item!.Id, folder, item.Created, item.From, item.To,
                item.Subject, item.Subject.Length > 0 ? item.Subject : Preview(item.Body), false))
            .OrderByDescending(item => item.Created).ToList();
    }

    public static object? Read(string folder, string id)
    {
        var path = PathFor(folder, id);
        if (!File.Exists(path)) return null;
        var json = File.ReadAllText(path);
        return folder == "receipts" ? ParseReceipt(json) : ParseMail(json);
    }

    public static bool Delete(string id)
    {
        var removed = false;
        foreach (var folder in Folders)
        {
            var path = PathFor(folder, id);
            if (!File.Exists(path)) continue;
            File.Delete(path);
            removed = true;
        }
        return removed;
    }

    private static async Task SaveMailAsync(string folder, MailMessage mail, CancellationToken cancellationToken)
    {
        await WriteJsonAsync(PathFor(folder, mail.Id), Serialize(mail), cancellationToken);
    }

    private static async Task WriteJsonAsync(string path, string json, CancellationToken cancellationToken)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            EnsureTree();
            await File.WriteAllTextAsync(path, json, cancellationToken);
        }
        finally
        {
            Gate.Release();
        }
    }

    private static string Root => Path.Combine(FileSystem.AppDataDirectory, "mail");
    private static string Folder(string folder) => Path.Combine(Root, folder);
    private static string PathFor(string folder, string id) => Path.Combine(Folder(folder), SafeId(id) + ".json");

    private static void EnsureTree()
    {
        foreach (var folder in Folders.Append("files").Append("attachments"))
            Directory.CreateDirectory(Folder(folder));
    }

    private static string SafeId(string value) => new(value.Select(character =>
        char.IsLetterOrDigit(character) || character is '-' or '_' ? character : '_').ToArray());
    private static string SafeFileName(string value) => string.IsNullOrWhiteSpace(value)
        ? "attachment.bin"
        : new string(Path.GetFileName(value).Select(character =>
            char.IsLetterOrDigit(character) || character is '.' or '-' or '_' ? character : '_').ToArray());
    private static long Now() => DateTimeOffset.UtcNow.ToUnixTimeSeconds();
    private static string Preview(string text) => text.Length <= 60 ? text : text[..60] + "...";
}
