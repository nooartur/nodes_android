using Microsoft.Maui.Layouts;

namespace nodes_android;

internal static class OperatorUi
{
    public static Label Heading(string text) => new()
    {
        Text = text,
        FontSize = 22,
        FontAttributes = FontAttributes.Bold,
        TextColor = Color.FromArgb("#17202A")
    };

    public static Label Caption(string text) => new()
    {
        Text = text,
        FontSize = 12,
        TextColor = Color.FromArgb("#667085")
    };

    public static Border Panel(View content) => new()
    {
        Stroke = Color.FromArgb("#D8DEE6"),
        StrokeThickness = 1,
        BackgroundColor = Colors.White,
        Padding = 14,
        Content = content
    };

    public static ScrollView PageBody(params IView[] children)
    {
        var layout = new VerticalStackLayout { Padding = 18, Spacing = 14 };
        foreach (var child in children)
        {
            layout.Children.Add(child);
        }

        return new ScrollView { Content = layout };
    }

    public static Button PendingButton(string text) => new() { Text = text, IsEnabled = false };

    public static void RenderContacts(HorizontalStackLayout ribbon, Action<string> select)
    {
        ribbon.Children.Clear();
        foreach (var contact in NodeState.LoadKnownContacts())
        {
            var button = new Button
            {
                Text = contact.NodeId[..2],
                CommandParameter = contact.NodeId,
                WidthRequest = 42,
                HeightRequest = 38,
                Padding = new Thickness(2),
                BackgroundColor = Color.FromArgb(contact.Online ? "#2563EB" : "#98A2B3"),
                TextColor = Colors.White
            };
            SemanticProperties.SetDescription(button,
                contact.NodeId + (contact.Online ? " online" : " offline"));
            button.Clicked += (_, _) => select(contact.NodeId);
            ribbon.Children.Add(button);
        }
    }
}

public sealed class ServicePage : ContentPage
{
    private readonly Label bootstrapStatus = new() { FontFamily = "monospace", LineBreakMode = LineBreakMode.WordWrap };
    private readonly Label actionStatus = OperatorUi.Caption(string.Empty);
    private readonly Entry routingTarget = new() { Placeholder = "Partner node_id" };
    private readonly HorizontalStackLayout routeContacts = new() { Spacing = 6 };

    public ServicePage()
    {
        Title = "Service";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Service"),
            OperatorUi.Panel(new VerticalStackLayout
            {
                Spacing = 10,
                Children =
                {
                    OperatorUi.Caption("Node service controls"),
                    new Label { Text = "Core running", FontFamily = "monospace" },
                    bootstrapStatus,
                    new Button
                    {
                        Text = "Import bootstrap.dat",
                        Command = new Command(async () => await ImportBootstrapAsync())
                    },
                    new Button
                    {
                        Text = "Reconnect",
                        Command = new Command(async () => await ReconnectAsync())
                    },
                    new Button
                    {
                        Text = "NETWORK RULES",
                        Command = new Command(async () => await Shell.Current.GoToAsync(nameof(NetworkRulesPage)))
                    },
                    new Button
                    {
                        Text = "Picture Identity",
                        Command = new Command(async () => await Shell.Current.GoToAsync(nameof(PictureIdentityPage)))
                    },
                    new Button
                    {
                        Text = "Backup node",
                        Command = new Command(async () => await BackupNodeAsync())
                    },
                    new Button
                    {
                        Text = "Find myself",
                        FontAttributes = FontAttributes.Bold,
                        HeightRequest = 54,
                        Command = new Command(async () => await FindMyselfAsync())
                    },
                    new Button
                    {
                        Text = "Shutdown node",
                        BackgroundColor = Color.FromArgb("#B42318"),
                        TextColor = Colors.White,
                        Command = new Command(async () => await ShutdownNodeAsync())
                    },
                    actionStatus
                }
            }),
            OperatorUi.Panel(new VerticalStackLayout
            {
                Spacing = 9,
                Children =
                {
                    OperatorUi.Caption("Route tools"),
                    new ScrollView
                    {
                        Orientation = ScrollOrientation.Horizontal,
                        HorizontalScrollBarVisibility = ScrollBarVisibility.Never,
                        HeightRequest = 46,
                        Content = routeContacts
                    },
                    routingTarget,
                    new FlexLayout
                    {
                        Direction = FlexDirection.Row,
                        Wrap = FlexWrap.Wrap,
                        Children =
                        {
                            RouteButton("Lookup", LookupAsync),
                            RouteButton("Resolve", ResolveAsync),
                            RouteButton("Punch", PunchAsync)
                        }
                    }
                }
            }));
        Refresh();
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        Refresh();
    }

    private void Refresh()
    {
        var entries = NodeState.LoadBootstraps();
        bootstrapStatus.Text = entries.Count == 0
            ? "bootstrap.dat: empty"
            : $"bootstrap.dat: {entries.Count}\n" + string.Join('\n', entries.Select(entry => entry.ToString()));
        OperatorUi.RenderContacts(routeContacts, nodeId => routingTarget.Text = nodeId);
    }

    private async Task ImportBootstrapAsync()
    {
        try
        {
            var selected = await FilePicker.Default.PickAsync(new PickOptions { PickerTitle = "Import bootstrap.dat" });
            if (selected is null)
            {
                return;
            }

            await using var stream = await selected.OpenReadAsync();
            using var reader = new StreamReader(stream);
            var result = NodeState.SaveBootstrap(await reader.ReadToEndAsync());
            actionStatus.Text = result.Message;
            Refresh();
            if (result.Success)
            {
                await ReconnectAsync();
            }
        }
        catch (Exception ex)
        {
            actionStatus.Text = ex.Message;
            NodeState.AppendEvent($"GUI_BOOTSTRAP_IMPORT_FAIL {ex.GetType().Name}: {ex.Message}");
        }
    }

    private async Task ReconnectAsync()
    {
        actionStatus.Text = "Connecting...";
        var result = await AndroidNodeTransport.StartBootstrapDiscoveryAsync();
        actionStatus.Text = result.Message;
        Refresh();
    }

    private static Button RouteButton(string text, Func<Task> action)
    {
        var button = new Button { Text = text, Margin = new Thickness(0, 0, 8, 0) };
        button.Clicked += async (_, _) => await action();
        return button;
    }

    private async Task LookupAsync()
    {
        actionStatus.Text = "Lookup...";
        actionStatus.Text = (await AndroidNodeTransport.StartLookupAsync(
            routingTarget.Text ?? string.Empty, "service:manual")).Message;
    }

    private async Task ResolveAsync()
    {
        actionStatus.Text = "Resolve...";
        actionStatus.Text = (await AndroidNodeTransport.StartResolveAsync(
            routingTarget.Text ?? string.Empty)).Message;
    }

    private async Task PunchAsync()
    {
        actionStatus.Text = "Punch...";
        actionStatus.Text = (await AndroidNodeTransport.StartPunchAsync(
            routingTarget.Text ?? string.Empty)).Message;
    }

    private async Task BackupNodeAsync()
    {
        actionStatus.Text = "Creating backup...";
        var result = await NodeBackupService.CreateAsync();
        actionStatus.Text = result.Message;
    }

    private async Task FindMyselfAsync()
    {
        actionStatus.Text = "Searching Downloads/2p2...";
        try
        {
            var candidate = await NodeBackupService.FindLatestAsync();
            if (candidate is null)
            {
                actionStatus.Text = "No 2P2 backup found";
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
                actionStatus.Text = "Restore cancelled";
                return;
            }

            actionStatus.Text = "Restoring node...";
            await AndroidNodeTransport.StopAsync();
            var result = await NodeBackupService.RestoreAsync(candidate);
            actionStatus.Text = result.Message;
            if (result.Success)
            {
                actionStatus.Text = "Activating restored node...";
                LocalCredentialService.ReloadFromStorage();
                if (!LocalCredentialService.IsUnlocked)
                {
                    App.ShowLocalCredentialLock();
                    return;
                }

                var reloaded = await AndroidNodeTransport.StartBootstrapDiscoveryAsync();
                actionStatus.Text = reloaded.Success
                    ? $"Node {result.NodeId} restored and online"
                    : $"Node {result.NodeId} restored; {reloaded.Message}";
                Refresh();
                await DisplayAlertAsync("Node restored",
                    $"This application is now node {result.NodeId}.", "OK");
            }
            else
            {
                await AndroidNodeTransport.StartBootstrapDiscoveryAsync();
            }
        }
        catch (Exception ex)
        {
            actionStatus.Text = ex.Message;
        }
    }

    private async Task ShutdownNodeAsync()
    {
        if (!await DisplayAlertAsync("Shutdown node",
                "Stop VPN, Relay, network listeners and close the application?", "Shutdown", "Cancel"))
            return;

        actionStatus.Text = "Stopping node...";
        await NodeShutdownService.ShutdownAsync();
#if ANDROID
        MainActivity.Current?.ExitApplication();
#endif
    }
}

public sealed class NetworkRulesPage : ContentPage
{
    private readonly Entry soft = Numeric("Oldest soft peers checked at startup (X)");
    private readonly Entry successes = Numeric("Successful checks for bootstrap (Y, min 8)");
    private readonly Entry stableHours = Numeric("Stable period, hours (Z, min 48)");
    private readonly Entry failures = Numeric("Consecutive failures before Lookup (W, min 8)");
    private readonly Entry failureHours = Numeric("Failure period, hours (T, min 48)");
    private readonly Entry lookupCycles = Numeric("Failed Lookup cycles before demotion (min 3)");
    private readonly Entry timeout = Numeric("Probe timeout, seconds");
    private readonly Entry lookupForwardLimit = Numeric("Lookup forwarding hops (0-8, default 5)");
    private readonly Entry punchAttempt = Numeric("Punch attempt, seconds (5-120, default 30)");
    private readonly Entry punchKeepalive = Numeric("Punch keepalive, seconds (5-60, default 15)");
    private readonly Switch forceRelay = new();
    private readonly Label status = OperatorUi.Caption(string.Empty);

    public NetworkRulesPage()
    {
        Title = "NETWORK RULES";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("NETWORK RULES"),
            OperatorUi.Caption("Counters are consecutive series. A successful check resets failures; a failed check resets successes. Both the counter and its minimum period must be satisfied."),
            soft, successes, stableHours, failures, failureHours, lookupCycles, timeout, lookupForwardLimit,
            punchAttempt, punchKeepalive,
            new HorizontalStackLayout
            {
                Spacing = 12,
                Children = { new Label { Text = "Force Relay", VerticalOptions = LayoutOptions.Center }, forceRelay }
            },
            new Button { Text = "Save rules", Command = new Command(Save) },
            status);
        LoadValues();
    }

    private static Entry Numeric(string placeholder) => new()
    {
        Placeholder = placeholder,
        Keyboard = Keyboard.Numeric
    };

    private void LoadValues()
    {
        var rules = NetworkRules.Load();
        soft.Text = rules.SoftProbeLimit.ToString();
        successes.Text = rules.BootstrapSuccesses.ToString();
        stableHours.Text = rules.BootstrapStableHours.ToString();
        failures.Text = rules.PeerFailures.ToString();
        failureHours.Text = rules.PeerFailureHours.ToString();
        lookupCycles.Text = rules.LookupCyclesBeforeDemotion.ToString();
        timeout.Text = rules.ProbeTimeoutSeconds.ToString();
        lookupForwardLimit.Text = rules.LookupForwardLimit.ToString();
        punchAttempt.Text = rules.PunchAttemptSeconds.ToString();
        punchKeepalive.Text = rules.PunchKeepaliveSeconds.ToString();
        forceRelay.IsToggled = rules.ForceRelay;
    }

    private void Save()
    {
        if (!long.TryParse(soft.Text, out var x) || !long.TryParse(successes.Text, out var y) ||
            !long.TryParse(stableHours.Text, out var z) || !long.TryParse(failures.Text, out var w) ||
            !long.TryParse(failureHours.Text, out var t) || !long.TryParse(lookupCycles.Text, out var u) ||
            !long.TryParse(timeout.Text, out var seconds) ||
            !long.TryParse(lookupForwardLimit.Text, out var lookupHops) ||
            !long.TryParse(punchAttempt.Text, out var punchSeconds) ||
            !long.TryParse(punchKeepalive.Text, out var keepaliveSeconds))
        {
            status.Text = "All values must be whole numbers";
            return;
        }
        var rules = new NetworkRules
        {
            SoftProbeLimit = x, BootstrapSuccesses = y, BootstrapStableHours = z,
            PeerFailures = w, PeerFailureHours = t, LookupCyclesBeforeDemotion = u,
            ProbeTimeoutSeconds = seconds,
            LookupForwardLimit = lookupHops,
            PunchAttemptSeconds = punchSeconds,
            PunchKeepaliveSeconds = keepaliveSeconds,
            ForceRelay = forceRelay.IsToggled
        };
        rules.Save();
        PunchTransport.Configure(rules);
        LoadValues();
        status.Text = $"network_rules.dat saved; Force Relay {(rules.ForceRelay ? "ON" : "OFF")}";
        NodeState.AppendEvent($"NETWORK_RULES_SAVE force_relay={(rules.ForceRelay ? 1 : 0)}");
    }
}

public sealed class SecurityPage : ContentPage
{
    private readonly Entry cryptoPeer = new() { Placeholder = "Partner node_id" };
    private readonly Entry cryptoSecret = new() { Placeholder = "Secret word", IsPassword = true };
    private readonly Entry cryptoBlock = new() { Placeholder = "Blocking time, seconds", Keyboard = Keyboard.Numeric, Text = "0" };
    private readonly Switch topsecureAll = new();
    private readonly Label cryptoStatus = OperatorUi.Caption(string.Empty);
    private readonly HorizontalStackLayout secureContacts = new() { Spacing = 6 };

    public SecurityPage()
    {
        Title = "Security";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Security"),
            OperatorUi.Panel(new VerticalStackLayout
            {
                Spacing = 10,
                Children =
                {
                    new Button
                    {
                        Text = "Local Security",
                        Command = new Command(async () =>
                            await Shell.Current.GoToAsync(nameof(LocalCredentialSettingsPage)))
                    }
                }
            }),
            OperatorUi.Panel(new VerticalStackLayout
            {
                Spacing = 10,
                Children =
                {
                    OperatorUi.Caption("Partners"),
                    new ScrollView
                    {
                        Orientation = ScrollOrientation.Horizontal,
                        HorizontalScrollBarVisibility = ScrollBarVisibility.Never,
                        HeightRequest = 46,
                        Content = secureContacts
                    },
                    new HorizontalStackLayout
                    {
                        Spacing = 10,
                        Children =
                        {
                            new Label { Text = "Top secret for all", VerticalTextAlignment = TextAlignment.Center },
                            topsecureAll
                        }
                    },
                    OperatorUi.Caption("Crypto"),
                    cryptoPeer,
                    cryptoSecret,
                    cryptoBlock,
                    new Button
                    {
                        Text = "Set crypto for partner",
                        Command = new Command(async () => await SetCryptoForPartnerAsync())
                    },
                    cryptoStatus
                }
            }));
        topsecureAll.Toggled += OnTopsecureAllToggled;
        cryptoPeer.TextChanged += (_, _) => RefreshCrypto();
        RefreshCrypto();
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        RefreshCrypto();
    }

    private void RefreshCrypto()
    {
        topsecureAll.Toggled -= OnTopsecureAllToggled;
        topsecureAll.IsToggled = NodeCryptoState.GlobalTopsecure;
        topsecureAll.OnColor = Color.FromArgb("#12B76A");
        RefreshSecureContacts();

        var peer = cryptoPeer.Text?.Trim() ?? string.Empty;
        if (peer.Length > 0)
        {
            cryptoStatus.Text = NodeCryptoState.Status(peer);
        }
        else
        {
            cryptoStatus.Text = $"topsecure-for-all {(topsecureAll.IsToggled ? "on" : "off")}";
        }

        topsecureAll.ThumbColor = topsecureAll.IsToggled ? Color.FromArgb("#12B76A") : Color.FromArgb("#D92D20");
        topsecureAll.Toggled += OnTopsecureAllToggled;
    }

    private void OnTopsecureAllToggled(object? sender, ToggledEventArgs e)
    {
        cryptoStatus.Text = NodeCryptoState.SetGlobalTopsecure(e.Value);
        RefreshCrypto();
    }

    private async Task SetCryptoForPartnerAsync()
    {
        var peer = cryptoPeer.Text?.Trim() ?? string.Empty;
        var word = cryptoSecret.Text ?? string.Empty;
        _ = ulong.TryParse(cryptoBlock.Text, out var blockSeconds);
        cryptoStatus.Text = NodeCryptoState.SetSecret(peer, word, blockSeconds);
        var offer = await AndroidNodeTransport.SendCryptoOfferAsync(peer);
        if (!offer.Success)
        {
            cryptoStatus.Text += $"; {offer.Message}";
        }
        if (blockSeconds > 0)
        {
            var block = await AndroidNodeTransport.SendCryptoBlockAsync(peer, blockSeconds);
            cryptoStatus.Text += $"; {block.Message}";
        }
        RefreshCrypto();
    }

    private void RefreshSecureContacts()
    {
        secureContacts.Children.Clear();
        var contacts = NodeState.LoadKnownContacts()
            .Select(item => item.NodeId)
            .Concat(NodeCryptoState.GetPeerStates().Select(item => item.PeerId))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .OrderBy(item => item, StringComparer.Ordinal)
            .ToList();

        if (contacts.Count == 0)
        {
            secureContacts.Children.Add(OperatorUi.Caption("No partners yet"));
            return;
        }

        foreach (var peerId in contacts)
        {
            secureContacts.Children.Add(BuildSecureContact(peerId));
        }
    }

    private View BuildSecureContact(string peerId)
    {
        var state = NodeCryptoState.GetPeerState(peerId);
        var top = state.OutboundStrong ? Color.FromArgb("#12B76A") : Color.FromArgb("#D92D20");
        var bottom = state.InboundStrong ? Color.FromArgb("#12B76A") : Color.FromArgb("#D92D20");
        var grid = new Grid
        {
            WidthRequest = 38,
            HeightRequest = 38,
            RowDefinitions =
            {
                new RowDefinition { Height = new GridLength(1, GridUnitType.Star) },
                new RowDefinition { Height = new GridLength(1, GridUnitType.Star) }
            }
        };
        grid.Add(new BoxView { Color = top }, 0, 0);
        grid.Add(new BoxView { Color = bottom }, 0, 1);
        var label = new Label
        {
            Text = peerId[..2].ToUpperInvariant(),
            FontSize = 12,
            FontAttributes = FontAttributes.Bold,
            TextColor = Colors.White,
            HorizontalTextAlignment = TextAlignment.Center,
            VerticalTextAlignment = TextAlignment.Center
        };
        grid.Add(label, 0, 0);
        grid.SetRowSpan(label, 2);

        var border = new Border
        {
            Stroke = Color.FromArgb("#D8DEE6"),
            StrokeThickness = cryptoPeer.Text?.Trim().Equals(peerId, StringComparison.OrdinalIgnoreCase) == true ? 3 : 1,
            Content = grid
        };
        border.GestureRecognizers.Add(new TapGestureRecognizer
        {
            Command = new Command(() =>
            {
                cryptoPeer.Text = peerId;
                RefreshCrypto();
            })
        });
        return border;
    }

}

public sealed class ChatPage : ContentPage
{
    private readonly Label bootstrapCount = new() { FontFamily = "monospace" };
    private readonly Label hardCount = new() { FontFamily = "monospace" };
    private readonly Label softCount = new() { FontFamily = "monospace" };
    private readonly Label runtimeCount = new() { FontFamily = "monospace" };
    private readonly HorizontalStackLayout runtimeContacts = new() { Spacing = 6 };
    private readonly Label messages = new()
    {
        FontFamily = "monospace",
        FontSize = 12,
        MinimumHeightRequest = 220,
        VerticalTextAlignment = TextAlignment.Start
    };
    private readonly Entry target = new() { Placeholder = "Node ID" };
    private readonly Editor message = new()
    {
        Placeholder = "Message",
        AutoSize = EditorAutoSizeOption.TextChanges,
        MinimumHeightRequest = 72
    };
    private readonly Label status = OperatorUi.Caption(string.Empty);
    private readonly IDispatcherTimer refreshTimer;

    public ChatPage()
    {
        Title = "Chat";
        BackgroundColor = Color.FromArgb("#F7F8FA");

        var lanes = new Grid
        {
            ColumnDefinitions = { new ColumnDefinition(new GridLength(104)), new ColumnDefinition(GridLength.Star) },
            RowDefinitions =
            {
                new RowDefinition(GridLength.Auto), new RowDefinition(GridLength.Auto),
                new RowDefinition(GridLength.Auto), new RowDefinition(GridLength.Auto)
            },
            RowSpacing = 8
        };
        var values = new[] { bootstrapCount, hardCount, softCount, runtimeCount };
        foreach (var item in new[] { ("Bootstrap:", 0), ("Hard:", 1), ("Soft:", 2), ("Runtime:", 3) })
        {
            var name = new Label { Text = item.Item1, FontAttributes = FontAttributes.Bold };
            var value = values[item.Item2];
            Grid.SetRow(name, item.Item2);
            Grid.SetRow(value, item.Item2);
            Grid.SetColumn(value, 1);
            lanes.Children.Add(name);
            lanes.Children.Add(value);
        }

        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Chat"),
            OperatorUi.Panel(lanes),
            OperatorUi.Caption("Contacts"),
            new ScrollView { Orientation = ScrollOrientation.Horizontal, Content = runtimeContacts },
            OperatorUi.Caption("Messages"),
            OperatorUi.Panel(messages),
            target,
            message,
            new Button { Text = "Send", Command = new Command(async () => await SendAsync()) },
            status);

        refreshTimer = Dispatcher.CreateTimer();
        refreshTimer.Interval = TimeSpan.FromSeconds(2);
        refreshTimer.Tick += (_, _) => Refresh();
        Refresh();
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        Refresh();
        refreshTimer.Start();
    }

    protected override void OnDisappearing()
    {
        refreshTimer.Stop();
        base.OnDisappearing();
    }

    private void Refresh()
    {
        bootstrapCount.Text = NodeState.LoadBootstraps().Count.ToString();
        hardCount.Text = NodeState.LoadPeers().Count.ToString();
        softCount.Text = NodeState.SoftPeerCount.ToString();
        var routes = AndroidNodeTransport.RuntimeNodeIds;
        runtimeCount.Text = routes.Count.ToString();
        messages.Text = NodeState.LoadChatHistory();
        OperatorUi.RenderContacts(runtimeContacts, nodeId => target.Text = nodeId);
    }

    private async Task SendAsync()
    {
        var result = await AndroidNodeTransport.SendChatAsync(target.Text ?? string.Empty, message.Text ?? string.Empty);
        status.Text = result.Message;
        if (result.Success)
        {
            message.Text = string.Empty;
        }

        Refresh();
    }
}

internal sealed class MailDraftPage : ContentPage
{
    private readonly Entry attachment = new() { Placeholder = "Attach", IsReadOnly = true };
    private readonly Label attachmentStatus = OperatorUi.Caption(string.Empty);
    private StagedAttachment? selectedAttachment;

    public MailDraftPage()
    {
        Title = "Mail";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        var folders = new HorizontalStackLayout { Spacing = 6 };
        foreach (var folder in new[] { "Inbox", "Outbox", "Sent", "Receipts", "Relay" })
        {
            folders.Children.Add(OperatorUi.PendingButton(folder));
        }

        var folderScroll = new ScrollView { Orientation = ScrollOrientation.Horizontal, Content = folders };
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Mail"),
            folderScroll,
            OperatorUi.Panel(new Label { Text = "No mail", FontFamily = "monospace", MinimumHeightRequest = 120 }),
            OperatorUi.Caption("View"),
            OperatorUi.Panel(new Label { Text = "Select a message", MinimumHeightRequest = 100 }),
            new Entry { Placeholder = "To: node_id" },
            new Grid
            {
                ColumnDefinitions = { new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Auto) },
                ColumnSpacing = 8,
                Children =
                {
                    attachment,
                    new Button
                    {
                        Text = "Browse",
                        Command = new Command(async () => await BrowseAttachmentAsync())
                    }.Column(1)
                }
            },
            attachmentStatus,
            new Entry { Placeholder = "Link" },
            new Editor { Placeholder = "Body", AutoSize = EditorAutoSizeOption.TextChanges, MinimumHeightRequest = 100 },
            new HorizontalStackLayout
            {
                Spacing = 8,
                Children = { OperatorUi.PendingButton("New"), OperatorUi.PendingButton("Send"), OperatorUi.PendingButton("Refresh") }
            });
    }

    private async Task BrowseAttachmentAsync()
    {
        try
        {
            var staged = await MailAttachmentStore.PickAndStageAsync();
            if (staged is null)
            {
                return;
            }

            selectedAttachment = staged;
            attachment.Text = staged.Name;
            attachmentStatus.Text = $"{staged.Size} bytes";
        }
        catch (Exception ex)
        {
            selectedAttachment = null;
            attachment.Text = string.Empty;
            attachmentStatus.Text = ex.Message;
            NodeState.AppendEvent($"GUI_MAIL_ATTACH_FAIL {ex.GetType().Name}: {ex.Message}");
        }
    }
}

public sealed class MailPage : ContentPage
{
    private readonly CollectionView list = new() { SelectionMode = SelectionMode.Single, HeightRequest = 170 };
    private readonly Label view = new() { FontFamily = "monospace", FontSize = 12, MinimumHeightRequest = 130 };
    private readonly Entry to = new() { Placeholder = "To: node_id" };
    private readonly Entry attachment = new() { Placeholder = "Attach", IsReadOnly = true };
    private readonly Entry link = new() { Placeholder = "Link" };
    private readonly Editor body = new() { Placeholder = "Body", AutoSize = EditorAutoSizeOption.TextChanges, MinimumHeightRequest = 100 };
    private readonly Label status = OperatorUi.Caption(string.Empty);
    private readonly HorizontalStackLayout contacts = new() { Spacing = 6 };
    private string folder = "inbox";
    private MailListEntry? selected;
    private StagedAttachment? selectedAttachment;

    public MailPage()
    {
        Title = "Mail";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        list.ItemTemplate = new DataTemplate(() =>
        {
            var label = new Label
            {
                FontFamily = "monospace",
                FontSize = 11,
                Padding = new Thickness(8, 7),
                LineBreakMode = LineBreakMode.TailTruncation
            };
            label.SetBinding(Label.TextProperty, nameof(MailListEntry.Display));
            return label;
        });
        list.SelectionChanged += OnSelectionChanged;

        var folders = new HorizontalStackLayout { Spacing = 6 };
        foreach (var name in new[] { "Inbox", "Outbox", "Sent", "Receipts", "Relay" })
        {
            var button = new Button { Text = name, Padding = new Thickness(10, 5), HeightRequest = 40 };
            button.Clicked += (_, _) => SelectFolder(name.ToLowerInvariant());
            folders.Children.Add(button);
        }

        var attachmentRow = new Grid
        {
            ColumnDefinitions = { new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Auto) },
            ColumnSpacing = 8,
            Children = { attachment, new Button { Text = "Browse", Command = new Command(async () => await BrowseAsync()) }.Column(1) }
        };
        var actions = new FlexLayout { Direction = FlexDirection.Row, Wrap = FlexWrap.Wrap };
        foreach (var action in new[]
                 {
                     ("New", (Func<Task>)NewAsync), ("Send", SendAsync), ("Retry all", RetryAllAsync),
                     ("Retry selected", RetrySelectedAsync), ("Refresh", RefreshAsync), ("Delete", DeleteAsync)
                 })
        {
            var button = new Button { Text = action.Item1, Margin = new Thickness(0, 0, 7, 7) };
            button.Clicked += async (_, _) => await action.Item2();
            actions.Children.Add(button);
        }

        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Mail"),
            new ScrollView { Orientation = ScrollOrientation.Horizontal, Content = folders },
            OperatorUi.Panel(list),
            OperatorUi.Caption("View"),
            OperatorUi.Panel(view),
            OperatorUi.Caption("Contacts"),
            new ScrollView { Orientation = ScrollOrientation.Horizontal, Content = contacts },
            to,
            attachmentRow,
            link,
            body,
            actions,
            status);
        SelectFolder("inbox");
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        OperatorUi.RenderContacts(contacts, nodeId => to.Text = nodeId);
        RefreshList();
    }

    private void SelectFolder(string value)
    {
        folder = value;
        selected = null;
        view.Text = string.Empty;
        RefreshList();
        status.Text = value;
    }

    private void RefreshList()
    {
        list.ItemsSource = MailStore.List(folder);
    }

    private void OnSelectionChanged(object? sender, SelectionChangedEventArgs e)
    {
        selected = e.CurrentSelection.FirstOrDefault() as MailListEntry;
        if (selected is null) return;
        var item = MailStore.Read(folder, selected.Id);
        view.Text = item switch
        {
            MailMessage mail => FormatMail(mail),
            MailReceipt receipt => $"Receipt: {receipt.Id}\nMail: {receipt.MailId}\nFrom: {receipt.From}\nStatus: {receipt.Status}",
            _ => "Not found"
        };
    }

    private static string FormatMail(MailMessage mail)
    {
        var objects = mail.Attachments.Count == 0 ? "" : "\nObjects:\n" + string.Join('\n',
            mail.Attachments.Select(item => $"{item.Kind}: {item.Name} ({item.Size})"));
        return $"ID: {mail.Id}\nFrom: {mail.From}\nTo: {mail.To}\nAttempts: {mail.Attempts}\n\n{mail.Body}{objects}";
    }

    private Task NewAsync()
    {
        selected = null;
        to.Text = body.Text = link.Text = attachment.Text = string.Empty;
        selectedAttachment = null;
        status.Text = "new mail";
        return Task.CompletedTask;
    }

    private async Task BrowseAsync()
    {
        var staged = await MailAttachmentStore.PickAndStageAsync();
        if (staged is null) return;
        selectedAttachment = staged;
        attachment.Text = $"{staged.Name} ({staged.Size})";
    }

    private async Task SendAsync()
    {
        var result = await AndroidNodeTransport.SendMailAsync(
            to.Text ?? string.Empty, body.Text ?? string.Empty, attachment: selectedAttachment, link: link.Text ?? string.Empty);
        status.Text = result.Message;
        if (result.Success)
        {
            await NewAsync();
            folder = "outbox";
        }
        RefreshList();
    }

    private async Task RetryAllAsync()
    {
        status.Text = $"retry started: {await AndroidNodeTransport.RetryAllMailAsync()}";
        RefreshList();
    }

    private async Task RetrySelectedAsync()
    {
        status.Text = selected is null ? "select outbox mail" :
            (await AndroidNodeTransport.RetryMailAsync(selected.Id)).Message;
        RefreshList();
    }

    private Task RefreshAsync()
    {
        RefreshList();
        status.Text = "refreshed";
        return Task.CompletedTask;
    }

    private Task DeleteAsync()
    {
        status.Text = selected is not null && MailStore.Delete(selected.Id) ? "deleted" : "select mail";
        selected = null;
        view.Text = string.Empty;
        RefreshList();
        return Task.CompletedTask;
    }
}

public sealed class ProgramsPage : ContentPage
{
    public ProgramsPage()
    {
        Title = "Programs";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Programs"),
            ProgramPanel("Frolov Chess", "Arena, live games and spectators", nameof(ChessPage)),
            ProgramPanel("Bluetooth Works", "Invite by Bluetooth and send seed.html", nameof(BluetoothPage)),
            ProgramPanel("Local Area Network Beacon", "Scan nearby devices and known ports", nameof(LanBeaconPage)),
            ProgramPanel("Relay / Tunnel", "Visible consent corridors", nameof(RelayPage)));
    }

    private static Border ProgramPanel(string title, string subtitle, string? route = null)
    {
        var button = new Button { Text = "Open", IsEnabled = route is not null };
        if (route is not null) button.Clicked += async (_, _) => await Shell.Current.GoToAsync(route);
        return OperatorUi.Panel(new Grid
        {
            ColumnDefinitions = { new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Auto) },
            Children =
            {
                new VerticalStackLayout
                {
                    Spacing = 4,
                    Children = { new Label { Text = title, FontAttributes = FontAttributes.Bold }, OperatorUi.Caption(subtitle) }
                },
                button.Column(1)
            }
        });
    }
}

public sealed class BluetoothPage : ContentPage
{
    private readonly Label status = OperatorUi.Caption("Ready. Bluetooth transfer uses Android pairing and share approval.");
    private readonly CollectionView devices = new() { SelectionMode = SelectionMode.Single, HeightRequest = 260 };
    private BluetoothInviteDevice? selected;
    private CancellationTokenSource? scan;

    public BluetoothPage()
    {
        Title = "Bluetooth Works";
        devices.ItemsSource = BluetoothInviteService.Devices;
        devices.ItemTemplate = new DataTemplate(() =>
        {
            var name = new Label { FontAttributes = FontAttributes.Bold };
            name.SetBinding(Label.TextProperty, nameof(BluetoothInviteDevice.Name));
            var detail = OperatorUi.Caption(string.Empty);
            detail.SetBinding(Label.TextProperty, new Binding(".", stringFormat: "{0}"));
            return OperatorUi.Panel(new VerticalStackLayout { Spacing = 4, Children = { name, detail } });
        });
        devices.SelectionChanged += (_, args) =>
            selected = args.CurrentSelection.FirstOrDefault() as BluetoothInviteDevice;

        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Bluetooth Works"),
            OperatorUi.Caption("Scan nearby Bluetooth devices, pair one selected device, then open Android Bluetooth transfer with seed.html attached."),
            new FlexLayout
            {
                Direction = FlexDirection.Row,
                Wrap = FlexWrap.Wrap,
                Children =
                {
                    ActionButton("Make phone visible", MakeDiscoverableAsync),
                    ActionButton("Scan devices", ScanAsync),
                    ActionButton("Pair selected", PairSelectedAsync),
                    ActionButton("Send seed.html", SendSeedAsync)
                }
            },
            status,
            OperatorUi.Panel(devices));
    }

    protected override void OnDisappearing()
    {
        scan?.Cancel();
        base.OnDisappearing();
    }

    private static Button ActionButton(string text, Func<Task> action)
    {
        var button = new Button { Text = text, Margin = new Thickness(0, 0, 8, 8) };
        button.Clicked += async (_, _) => await action();
        return button;
    }

    private async Task MakeDiscoverableAsync()
    {
        status.Text = await BluetoothInviteService.MakeDiscoverableAsync();
    }

    private async Task ScanAsync()
    {
        scan?.Cancel();
        scan?.Dispose();
        scan = new CancellationTokenSource();
        status.Text = "Scanning Bluetooth devices...";
        try
        {
            status.Text = await BluetoothInviteService.ScanAsync(scan.Token);
        }
        catch (OperationCanceledException)
        {
            status.Text = "Bluetooth scan cancelled";
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
        }
    }

    private async Task PairSelectedAsync()
    {
        if (selected is null)
        {
            status.Text = "Select a Bluetooth device first";
            return;
        }

        status.Text = await BluetoothInviteService.PairAsync(selected);
    }

    private async Task SendSeedAsync()
    {
        if (selected is null)
        {
            status.Text = "Select a Bluetooth device first";
            return;
        }

        status.Text = "Preparing seed.html...";
        try
        {
            status.Text = await BluetoothInviteService.SendSeedAsync(selected);
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
        }
    }
}

public sealed class LanBeaconPage : ContentPage
{
    private readonly Label status = OperatorUi.Caption("Ready to scan 254 LAN addresses × 20 ports");
    private readonly Label results = new() { FontFamily = "monospace", FontSize = 12, LineBreakMode = LineBreakMode.WordWrap };
    private CancellationTokenSource? scan;

    public LanBeaconPage()
    {
        Title = "LAN Beacon";
        var start = new Button { Text = "Scan local network" };
        var cancel = new Button { Text = "Cancel" };
        start.Clicked += async (_, _) => await StartAsync(start);
        cancel.Clicked += (_, _) => scan?.Cancel();
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("LAN Beacon"),
            OperatorUi.Caption("Active /24 scan: 254 addresses and 20 known TCP ports, plus normal 2P2 beacon discovery."),
            new HorizontalStackLayout { Spacing = 8, Children = { start, cancel } },
            status,
            OperatorUi.Panel(results));
    }

    private async Task StartAsync(Button button)
    {
        scan?.Cancel(); scan?.Dispose(); scan = new CancellationTokenSource();
        button.IsEnabled = false; results.Text = string.Empty;
        var progress = new Progress<(int Done, int Total)>(value => status.Text = $"Scanning {value.Done}/{value.Total}...");
        try
        {
            var devices = await LanScannerService.ScanAsync(progress, scan.Token);
            results.Text = devices.Count == 0 ? "No devices with known open ports" : string.Join(Environment.NewLine, devices);
            status.Text = $"Found {devices.Count} devices";
        }
        catch (OperationCanceledException) { status.Text = "Scan cancelled"; }
        catch (Exception ex) { status.Text = ex.Message; }
        finally { button.IsEnabled = true; }
    }
}

public sealed class RelayPage : ContentPage
{
    private readonly Button toggle = new();
    private readonly Entry peer = new() { Placeholder = "Node ID" };
    private readonly HorizontalStackLayout contacts = new() { Spacing = 6 };
    private readonly Label tunnelList = new() { FontFamily = "monospace", FontSize = 11, MinimumHeightRequest = 150 };
    private readonly Label permissions = new() { FontFamily = "monospace", FontSize = 11 };
    private readonly Label traffic = new() { FontFamily = "monospace", FontSize = 11 };
    private readonly Label phoneVpn = new() { FontFamily = "monospace", FontSize = 11 };
    private readonly Label status = OperatorUi.Caption(string.Empty);
    private readonly IDispatcherTimer timer;

    public RelayPage()
    {
        Title = "Relay / Tunnel";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        toggle.Clicked += (_, _) => { if (RelayService.IsRunning) RelayService.Stop(); else RelayService.Start(); Refresh(); };
        var actions = new FlexLayout { Direction = FlexDirection.Row, Wrap = FlexWrap.Wrap };
        foreach (var action in new[]
                 {
                     ("Request tunnel", (Func<Task>)(() => Act(RelayService.RequestAsync))),
                     ("Approve", () => Act(RelayService.ApproveAsync)),
                     ("Allow peer", AllowAsync),
                     ("Reject", () => Act(RelayService.RejectAsync)),
                     ("Cancel", () => Act(RelayService.CancelAsync)),
                     ("Close", () => Act(RelayService.CloseAsync)),
                     ("Revoke", () => Act(RelayService.RevokeAsync))
                 })
        {
            var button = new Button { Text = action.Item1, Margin = new Thickness(0, 0, 7, 7) };
            button.Clicked += async (_, _) => await action.Item2();
            actions.Children.Add(button);
        }

        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Forwarding / Relay"),
            toggle,
            OperatorUi.Caption("Known runtime nodes"),
            new ScrollView { Orientation = ScrollOrientation.Horizontal, Content = contacts },
            peer,
            actions,
            new HorizontalStackLayout
            {
                Spacing = 8,
                Children =
                {
                    new Button { Text = "Start SOCKS", Command = new Command(async () => await StartSocksAsync()) },
                    new Button { Text = "Stop SOCKS", Command = new Command(async () => await StopSocksAsync()) }
                }
            },
            traffic,
            OperatorUi.Caption("Phone VPN"),
            new HorizontalStackLayout
            {
                Spacing = 8,
                Children =
                {
                    new Button { Text = "Start Phone VPN", Command = new Command(async () => await StartPhoneVpnAsync()) },
                    new Button { Text = "Stop Phone VPN", Command = new Command(async () => await StopPhoneVpnAsync()) }
                }
            },
            phoneVpn,
            OperatorUi.Caption("Corridors"),
            OperatorUi.Panel(tunnelList),
            OperatorUi.Caption("Allowed peers"),
            OperatorUi.Panel(permissions),
            status);

        timer = Dispatcher.CreateTimer();
        timer.Interval = TimeSpan.FromSeconds(2);
        timer.Tick += (_, _) => Refresh();
        Refresh();
    }

    protected override void OnAppearing() { base.OnAppearing(); Refresh(); timer.Start(); }
    protected override void OnDisappearing() { timer.Stop(); base.OnDisappearing(); }

    private void Refresh()
    {
        toggle.Text = RelayService.IsRunning ? "Stop Relay" : "Start Relay";
        OperatorUi.RenderContacts(contacts, nodeId => peer.Text = nodeId);
        var tunnels = RelayService.Snapshot();
        tunnelList.Text = tunnels.Count == 0 ? "No relay corridors" : string.Join('\n', tunnels.Select(item =>
            $"{item.PeerNodeId[..Math.Min(12, item.PeerNodeId.Length)]} | {item.Direction} | {item.State}" +
            (item.Reason.Length == 0 ? "" : " | " + item.Reason)));
        var allowed = RelayService.PermittedClients();
        permissions.Text = allowed.Count == 0 ? "None" : string.Join('\n', allowed);
        var stats = RelayTrafficService.Stats();
        traffic.Text = RelayTrafficService.SocksRunning
            ? $"SOCKS 127.0.0.1:{RelayTrafficService.SocksPort} | sessions={stats.Sessions} in/out={stats.BytesIn}/{stats.BytesOut}"
            : $"SOCKS stopped | sessions={stats.Sessions}";
        var vpn = SystemTunnel.Current.Status;
        phoneVpn.Text = $"{vpn.State} | {vpn.Message}";
    }

    private async Task Act(Func<string, CancellationToken, Task<NodeActionResult>> action)
    {
        var result = await action(peer.Text ?? string.Empty, CancellationToken.None);
        status.Text = result.Message;
        Refresh();
    }

    private Task AllowAsync()
    {
        status.Text = RelayService.Allow(peer.Text ?? string.Empty) ? "peer allowed" : "invalid peer";
        Refresh();
        return Task.CompletedTask;
    }

    private async Task StartSocksAsync()
    {
        var result = await RelayTrafficService.StartSocksAsync(peer.Text ?? string.Empty);
        status.Text = result.Message;
        Refresh();
    }

    private async Task StopSocksAsync()
    {
        await RelayTrafficService.StopSocksAsync();
        status.Text = "SOCKS stopped";
        Refresh();
    }

    private async Task StartPhoneVpnAsync()
    {
        var result = await SystemTunnel.Current.StartAsync(peer.Text ?? string.Empty);
        status.Text = result.Message;
        Refresh();
    }

    private async Task StopPhoneVpnAsync()
    {
        await SystemTunnel.Current.StopAsync();
        status.Text = "Phone VPN stopped";
        Refresh();
    }
}

public sealed class FilesPage : ContentPage
{
    public FilesPage()
    {
        Title = "Files";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Files"),
            OperatorUi.Caption("Mail files"),
            OperatorUi.Panel(new Label
            {
                Text = "No files",
                FontFamily = "monospace",
                MinimumHeightRequest = 360,
                VerticalTextAlignment = TextAlignment.Start
            }));
    }
}

internal static class GridPlacement
{
    public static T Column<T>(this T view, int column) where T : BindableObject
    {
        Grid.SetColumn(view, column);
        return view;
    }
}
