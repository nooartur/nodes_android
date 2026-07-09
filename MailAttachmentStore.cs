namespace nodes_android;

internal static class MailAttachmentStore
{
    public static async Task<StagedAttachment?> PickAndStageAsync(
        CancellationToken cancellationToken = default)
    {
        var selected = await FilePicker.Default.PickAsync(new PickOptions
        {
            PickerTitle = "Attach file"
        });
        if (selected is null)
        {
            return null;
        }

        var safeName = SanitizeFileName(selected.FileName);
        var directory = Path.Combine(FileSystem.AppDataDirectory, "mail", "attachments", "drafts");
        Directory.CreateDirectory(directory);
        var destination = Path.Combine(directory, $"{Guid.NewGuid():N}_{safeName}");
        var temporary = destination + ".tmp";

        try
        {
            await using var source = await selected.OpenReadAsync();
            await using (var target = new FileStream(
                             temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None,
                             81920, FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                await source.CopyToAsync(target, cancellationToken);
                await target.FlushAsync(cancellationToken);
            }

            File.Move(temporary, destination);
            var size = new FileInfo(destination).Length;
            NodeState.AppendEvent($"GUI_MAIL_ATTACH {safeName} size={size}");
            return new StagedAttachment(safeName, destination, size);
        }
        finally
        {
            if (File.Exists(temporary))
            {
                File.Delete(temporary);
            }
        }
    }

    private static string SanitizeFileName(string value)
    {
        var invalid = Path.GetInvalidFileNameChars().ToHashSet();
        var name = new string(Path.GetFileName(value)
            .Select(character => invalid.Contains(character) ? '_' : character)
            .ToArray());
        return string.IsNullOrWhiteSpace(name) ? "attachment.bin" : name;
    }
}
