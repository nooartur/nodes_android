namespace nodes_android;

internal sealed class LocalCredentialPage : ContentPage
{
    private readonly Entry credential = new() { IsPassword = true, Placeholder = "Local credential" };
    private readonly Label status = new() { FontSize = 12, TextColor = Color.FromArgb("#667085") };
    private readonly Button unlock = new() { Text = "Unlock" };
    private readonly Button findMyself = new() { Text = "Find myself from backup" };
    private readonly IDispatcherTimer timer;

    public event EventHandler? Unlocked;

    public LocalCredentialPage()
    {
        Title = "Unlock node";
        unlock.Clicked += OnUnlockClicked;
        findMyself.Clicked += OnFindMyselfClicked;
        credential.Completed += OnUnlockClicked;
        Content = new Grid
        {
            Padding = 28,
            Children =
            {
                new VerticalStackLayout
                {
                    VerticalOptions = LayoutOptions.Center,
                    Spacing = 14,
                    Children =
                    {
                        new Image
                        {
                            Source = "noods_label.png",
                            HeightRequest = 42,
                            WidthRequest = 168,
                            Aspect = Aspect.AspectFit,
                            HorizontalOptions = LayoutOptions.Start
                        },
                        new Label { Text = "Enter the local credential to start this node." },
                        credential,
                        unlock,
                        findMyself,
                        status
                    }
                }
            }
        };
        timer = Dispatcher.CreateTimer();
        timer.Interval = TimeSpan.FromSeconds(1);
        timer.Tick += (_, _) => RefreshDelay();
        timer.Start();
        RefreshDelay();
    }

    private async void OnUnlockClicked(object? sender, EventArgs e)
    {
        unlock.IsEnabled = false;
        try
        {
            var result = await LocalCredentialService.UnlockAsync(credential.Text ?? string.Empty);
            credential.Text = string.Empty;
            if (result.Success)
            {
                timer.Stop();
                Unlocked?.Invoke(this, EventArgs.Empty);
                return;
            }
            status.Text = result.Message;
            RefreshDelay();
        }
        catch (Exception)
        {
            credential.Text = string.Empty;
            status.Text = "Local credential storage is unavailable";
            unlock.IsEnabled = true;
        }
    }

    private async void OnFindMyselfClicked(object? sender, EventArgs e)
    {
        unlock.IsEnabled = false;
        findMyself.IsEnabled = false;
        status.Text = "Searching Downloads/2p2...";
        try
        {
            var candidate = await NodeBackupService.FindLatestAsync();
            if (candidate is null)
            {
                status.Text = "No 2P2 backup found";
                return;
            }

            var created = DateTimeOffset.FromUnixTimeSeconds(candidate.Created).ToLocalTime();
            var confirmed = await DisplayAlertAsync(
                "Find myself",
                $"Restore node {candidate.NodeId}?\nBackup: {created:g}",
                "Restore",
                "Cancel");
            if (!confirmed)
            {
                status.Text = "Restore cancelled";
                return;
            }

            status.Text = "Restoring node...";
            await AndroidNodeTransport.StopAsync();
            var result = await NodeBackupService.RestoreAsync(candidate);
            LocalCredentialService.ReloadFromStorage();
            credential.Text = string.Empty;

            if (!result.Success)
            {
                status.Text = result.Message;
                return;
            }

            if (LocalCredentialService.IsUnlocked)
            {
                timer.Stop();
                Unlocked?.Invoke(this, EventArgs.Empty);
                return;
            }

            status.Text = $"Node {result.NodeId} restored. Enter its local credential.";
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
        }
        finally
        {
            findMyself.IsEnabled = true;
            RefreshDelay();
        }
    }

    private void RefreshDelay()
    {
        var retry = LocalCredentialService.RetryAfter;
        unlock.IsEnabled = retry <= TimeSpan.Zero;
        if (retry > TimeSpan.Zero)
            status.Text = $"Try again in {Math.Ceiling(retry.TotalSeconds)} seconds";
    }
}

internal sealed class LocalCredentialSettingsPage : ContentPage
{
    private readonly Entry currentCredential = new() { IsPassword = true, Placeholder = "Current credential" };
    private readonly Entry credential = new() { IsPassword = true, Placeholder = "New local credential" };
    private readonly Entry confirmation = new() { IsPassword = true, Placeholder = "Repeat credential" };
    private readonly Label status = new() { FontSize = 12, TextColor = Color.FromArgb("#667085") };

    public LocalCredentialSettingsPage()
    {
        Title = "Local Security";
        var save = new Button { Text = "Save" };
        save.Clicked += OnSaveClicked;
        Content = new ScrollView
        {
            Content = new VerticalStackLayout
            {
                Padding = 22,
                Spacing = 14,
                Children =
                {
                    new Label { Text = "Local Security", FontSize = 22, FontAttributes = FontAttributes.Bold },
                    new Label { Text = "The credential may have any length. Enter the current credential, then leave both new fields empty to disable local protection." },
                    currentCredential,
                    credential,
                    confirmation,
                    save,
                    status
                }
            }
        };
    }

    private async void OnSaveClicked(object? sender, EventArgs e)
    {
        var value = credential.Text ?? string.Empty;
        if (!string.Equals(value, confirmation.Text ?? string.Empty, StringComparison.Ordinal))
        {
            status.Text = "Credentials do not match";
            return;
        }
        var result = await LocalCredentialService.ChangeAsync(currentCredential.Text ?? string.Empty, value);
        currentCredential.Text = credential.Text = confirmation.Text = string.Empty;
        status.Text = result.RetryAfter > TimeSpan.Zero
            ? $"{result.Message}. Try again in {Math.Ceiling(result.RetryAfter.TotalSeconds)} seconds"
            : result.Message;
    }
}
