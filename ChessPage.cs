namespace nodes_android;

public sealed class ChessPage : ContentPage
{
    private static readonly Color Purple = Color.FromArgb("#431188");
    private static readonly Color WaitBrown = Color.FromArgb("#9C6A27");
    private static readonly Color Cream = Color.FromArgb("#FFF9EF");
    private static readonly Color LightSquare = Color.FromArgb("#F1D5A6");
    private static readonly Color DarkSquare = Color.FromArgb("#BE8A5F");

    private readonly string databasePath = Path.Combine(FileSystem.AppDataDirectory, "chess.sqlite");
    private readonly string programBusPath = Path.Combine(FileSystem.AppDataDirectory, "program_bus.sqlite");
    private readonly ContentView screen = new();
    private Label arenaStatus = null!;
    private VerticalStackLayout arenaRows = null!;
    private Label gameStatus = null!;
    private readonly IDispatcherTimer timer;
    private string? currentGameId;
    private bool showingOfferForm;
    private bool showingProfileForm;
    private bool showingArchive;
    private bool viewingArchivedGame;
    private bool archiveIsRemote;
    private string archiveArbiterNodeId = string.Empty;
    private int archiveOffset;
    private ChessArchiveSnapshot remoteArchive = new();
    private ChessPlayerProfile localProfile = new();
    private DateTime nextProfilePublish = DateTime.MinValue;
    private ulong archiveSequence;
    private ulong archiveLastSequence;
    private string pendingArchivedGameId = string.Empty;
    private bool busy;
    private bool arenaInitialized;
    private bool networkStartupStarted;
    private DateTime lastNetworkRequest = DateTime.MinValue;
    private DateTime lastArbiterLookup = DateTime.MinValue;
    private string networkDiagnostic = string.Empty;
    private readonly HashSet<string> knownGames = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> pendingOfferWithdrawals = new(StringComparer.OrdinalIgnoreCase);
    private string? selectedReservePiece;
    private string? selectedSourceSquare;
    private ulong? pendingBoardSequence;
    private string pendingBoardMessage = string.Empty;
    private bool boardActionBusy;
    private string lastRenderedGameState = string.Empty;
    private bool offerDrawWithNextMove;
    private string lastOwnChat = string.Empty;
    private string lastOpponentChat = string.Empty;
    private long lastOwnChatOrder;
    private long lastOpponentChatOrder;
    private long chatOrder;
    private Label? chatTranscript;
    private Label? topClock;
    private Label? bottomClock;
    private long authoritativeWhiteTimeMs;
    private long authoritativeBlackTimeMs;
    private bool whiteClockRunning;
    private bool blackClockRunning;
    private bool blackAtBottomForClock;
    private long clockBaselineTicks;
    private readonly Dictionary<string, Border> reserveSelectionBorders =
        new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, Border> boardSelectionBorders =
        new(StringComparer.OrdinalIgnoreCase);

    public ChessPage()
    {
        Title = "Frolov Chess";
        BackgroundColor = Cream;
        Content = screen;
        timer = Dispatcher.CreateTimer();
        timer.Interval = TimeSpan.FromSeconds(1);
        timer.Tick += async (_, _) => await RefreshAsync();
        ShowArena();
    }

    protected override async void OnAppearing()
    {
        base.OnAppearing();
        timer.Start();
        if (!networkStartupStarted)
        {
            networkStartupStarted = true;
            try
            {
                // MainPage used to perform this operation.  ChessPage is now
                // the APK entry point, so it must bring up the embedded node
                // and bootstrap discovery itself.
                await AndroidNodeTransport.StartBootstrapDiscoveryAsync();
            }
            catch (Exception exception)
            {
                NodeState.AppendEvent(
                    $"CHESS_START_FAIL {exception.GetType().Name}: {exception.Message}");
            }
        }
        await RefreshAsync();
    }

    protected override void OnDisappearing()
    {
        timer.Stop();
        base.OnDisappearing();
    }

    protected override bool OnBackButtonPressed()
    {
        if (currentGameId is null && !showingOfferForm && !showingProfileForm && !showingArchive)
            return base.OnBackButtonPressed();
        if (viewingArchivedGame)
        {
            ShowArchive(archiveIsRemote, archiveArbiterNodeId, archiveOffset);
            return true;
        }
        ShowArena();
        _ = RefreshAsync();
        return true;
    }

    private void ShowArena()
    {
        screen.Content = null;
        currentGameId = null;
        showingOfferForm = false;
        showingProfileForm = false;
        showingArchive = false;
        viewingArchivedGame = false;
        // MAUI/Android views have exactly one native parent. Recreate the
        // arena controls instead of attaching objects from an old visual tree.
        arenaStatus = new Label
        {
            FontSize = 12,
            TextColor = Colors.DimGray,
            MaxLines = 1,
            LineBreakMode = LineBreakMode.TailTruncation,
            HeightRequest = 22
        };
        arenaRows = new VerticalStackLayout { Spacing = 8 };
        var logo = new Image
        {
            Source = "chess_knight.gif",
            HeightRequest = 48,
            WidthRequest = 80,
            HorizontalOptions = LayoutOptions.Start,
            IsAnimationPlaying = true
        };
        var profile = PurpleButton("PROFILE");
        profile.FontSize = 10;
        profile.Clicked += (_, _) => ShowProfileForm();
        var archive = PurpleButton("ARCHIVE");
        archive.FontSize = 10;
        archive.Clicked += async (_, _) => await ChooseArchiveAsync();
        var refresh = PurpleButton("↻");
        refresh.WidthRequest = 52;
        refresh.Clicked += async (_, _) =>
        {
            arenaStatus.Text = "Refreshing Chess network…";
            await RefreshAsync(true);
        };
        var header = new Grid
        {
            ColumnDefinitions =
            {
                new ColumnDefinition(GridLength.Star),
                new ColumnDefinition(GridLength.Auto),
                new ColumnDefinition(GridLength.Auto),
                new ColumnDefinition(GridLength.Auto)
            },
            ColumnSpacing = 3,
            Children = { logo }
        };
        header.Add(profile, 1, 0);
        header.Add(archive, 2, 0);
        header.Add(refresh, 3, 0);

        var body = new VerticalStackLayout
        {
            Padding = new Thickness(14, 10, 14, 24),
            Spacing = 12,
            Children =
            {
                header,
                arenaStatus,
                arenaRows
            }
        };
        screen.Content = new ScrollView { Content = body };
    }

    private void ShowGame(string gameId)
    {
        showingOfferForm = false;
        showingProfileForm = false;
        showingArchive = false;
        viewingArchivedGame = false;
        currentGameId = gameId;
        selectedReservePiece = null;
        selectedSourceSquare = null;
        pendingBoardSequence = null;
        pendingBoardMessage = string.Empty;
        lastRenderedGameState = string.Empty;
        offerDrawWithNextMove = false;
        lastOwnChat = string.Empty;
        lastOpponentChat = string.Empty;
        chatOrder = 0;
        gameStatus = new Label
        {
            FontSize = 12,
            TextColor = Colors.DimGray,
            HorizontalTextAlignment = TextAlignment.Center
        };
        screen.Content = BuildGameLoadingView();
        _ = RefreshAsync();
    }

    private void ShowArchivedGame(string gameId, ulong lastSequence)
    {
        ShowGame(gameId);
        viewingArchivedGame = true;
        archiveLastSequence = lastSequence;
        archiveSequence = lastSequence;
        _ = RefreshAsync();
    }

    private View BuildGameLoadingView() => new VerticalStackLayout
    {
        Padding = 16,
        Spacing = 16,
        Children =
        {
            ArenaButton(),
            new ActivityIndicator { IsRunning = true, Color = Purple },
            new Label { Text = "Loading the verified game…", HorizontalTextAlignment = TextAlignment.Center }
        }
    };

    private void ShowProfileForm()
    {
        currentGameId = null;
        showingArchive = false;
        showingOfferForm = false;
        showingProfileForm = true;
        var login = ProfileEntry("Login *", localProfile.Login);
        var email = ProfileEntry("E-mail *", localProfile.Email, Keyboard.Email);
        var fullName = ProfileEntry("Full name *", localProfile.FullName);
        var country = ProfileEntry("Country", localProfile.Country);
        var city = ProfileEntry("City", localProfile.City);
        var address = ProfileEntry("Address", localProfile.Address);
        var phone = ProfileEntry("Phone", localProfile.Phone, Keyboard.Telephone);
        var fax = ProfileEntry("Fax", localProfile.Fax, Keyboard.Telephone);
        var fideRating = ProfileEntry("FIDE rating", localProfile.FideRating, Keyboard.Numeric);
        var fideId = ProfileEntry("FIDE ID", localProfile.FideId);
        var save = PurpleButton("SAVE PROFILE");
        save.Clicked += async (_, _) =>
        {
            if (string.IsNullOrWhiteSpace(login.Text) || string.IsNullOrWhiteSpace(email.Text) ||
                string.IsNullOrWhiteSpace(fullName.Text))
            {
                await DisplayAlert("Player profile", "Login, e-mail and full name are required.", "OK");
                return;
            }
            save.IsEnabled = false;
            try
            {
                var value = new ChessPlayerProfile
                {
                    Login = login.Text.Trim(), Email = email.Text.Trim(), FullName = fullName.Text.Trim(),
                    Country = country.Text?.Trim() ?? string.Empty, City = city.Text?.Trim() ?? string.Empty,
                    Address = address.Text?.Trim() ?? string.Empty, Phone = phone.Text?.Trim() ?? string.Empty,
                    Fax = fax.Text?.Trim() ?? string.Empty, FideRating = fideRating.Text?.Trim() ?? string.Empty,
                    FideId = fideId.Text?.Trim() ?? string.Empty
                };
                localProfile = await Task.Run(() => NooChessNative.SavePlayerProfile(
                    databasePath, programBusPath, value));
                if (!localProfile.Ok) throw new InvalidOperationException(localProfile.Error);
                var published = await Task.Run(() =>
                    NooChessNative.PublishPlayerProfile(databasePath, programBusPath));
                if (!published.Ok) throw new InvalidOperationException(published.Error);
                nextProfilePublish = DateTime.UtcNow.AddMinutes(1);
                ShowArena();
                arenaStatus.Text = "Profile saved · ffG 1450. Published to the arbiter.";
            }
            catch (Exception ex)
            {
                save.IsEnabled = true;
                await DisplayAlert("Player profile", ex.Message, "OK");
            }
        };
        screen.Content = new ScrollView
        {
            Content = new VerticalStackLayout
            {
                Padding = 16, Spacing = 8,
                Children =
                {
                    ArenaButton(),
                    new Label { Text = "PLAYER PROFILE", FontSize = 20, FontAttributes = FontAttributes.Bold, TextColor = Purple },
                    new Label { Text = localProfile.Found ? $"ffG {localProfile.Ffg:0.####}" : "New player · starting ffG 1450", TextColor = Colors.DimGray },
                    login, email, fullName, country, city, address, phone, fax, fideRating, fideId, save
                }
            }
        };
    }

    private static Entry ProfileEntry(string placeholder, string value, Keyboard? keyboard = null) => new()
    {
        Placeholder = placeholder,
        Text = value,
        Keyboard = keyboard ?? Keyboard.Default
    };

    private async Task ChooseArchiveAsync()
    {
        ChessRuntimeSnapshot runtime;
        try { runtime = await Task.Run(() => NooChessNative.ReadRuntime(programBusPath)); }
        catch (Exception ex) { await DisplayAlert("Archive", ex.Message, "OK"); return; }
        var choices = new List<string> { "MY ARCHIVE" };
        choices.AddRange(runtime.Arbiters.Select(a => "ARBITER " + Short(a.NodeId)));
        var choice = await DisplayActionSheet("Archive", "CANCEL", null, choices.ToArray());
        if (string.Equals(choice, "MY ARCHIVE", StringComparison.Ordinal))
            ShowArchive(false, string.Empty, 0);
        else if (!string.IsNullOrWhiteSpace(choice) && choice.StartsWith("ARBITER ", StringComparison.Ordinal))
        {
            var index = choices.IndexOf(choice) - 1;
            if (index >= 0 && index < runtime.Arbiters.Count)
                ShowArchive(true, runtime.Arbiters[index].NodeId, 0);
        }
    }

    private void ShowArchive(bool remote, string arbiterNodeId, int offset)
    {
        currentGameId = null;
        showingOfferForm = false;
        showingProfileForm = false;
        showingArchive = true;
        viewingArchivedGame = false;
        archiveIsRemote = remote;
        archiveArbiterNodeId = arbiterNodeId;
        archiveOffset = Math.Max(0, offset);
        screen.Content = new VerticalStackLayout
        {
            Padding = 16, Spacing = 12,
            Children =
            {
                ArenaButton(),
                new Label { Text = remote ? $"ARBITER ARCHIVE · {Short(arbiterNodeId)}" : "MY ARCHIVE", FontSize = 20, FontAttributes = FontAttributes.Bold, TextColor = Purple },
                new ActivityIndicator { IsRunning = true, Color = Purple }
            }
        };
        _ = LoadArchiveAsync();
    }

    private async Task LoadArchiveAsync()
    {
        try
        {
            if (archiveIsRemote)
            {
                var requested = await Task.Run(() => NooChessNative.RequestArchive(
                    programBusPath, archiveArbiterNodeId, "", "", "", archiveOffset));
                if (!requested.Ok) throw new InvalidOperationException(requested.Error);
                RenderArchive(remoteArchive, "Waiting for the arbiter archive…");
            }
            else
            {
                var archive = await Task.Run(() => NooChessNative.ListArchive(databasePath));
                RenderArchive(archive, string.Empty);
            }
        }
        catch (Exception ex) { RenderArchive(new ChessArchiveSnapshot(), ex.Message); }
    }

    private void RenderArchive(ChessArchiveSnapshot archive, string status)
    {
        if (!showingArchive) return;
        var rows = new VerticalStackLayout { Spacing = 7 };
        foreach (var game in archive.Games.Take(10))
        {
            var title = $"{Short(game.WhiteNodeId)} — {Short(game.BlackNodeId)}";
            var details = $"{game.Variant} · {game.Result} · {Clock(game.InitialTimeMs)} + {game.IncrementMs / 1000}s";
            rows.Children.Add(ArenaRow("VIEW", title, details, true,
                archiveIsRemote
                    ? () => _ = RequestRemoteArchivedGameAsync(game)
                    : () => ShowArchivedGame(game.GameId, game.Sequence)));
        }
        if (archive.Games.Count == 0)
            rows.Children.Add(new Label { Text = string.IsNullOrWhiteSpace(status) ? "No archived games found." : status, TextColor = Colors.DimGray });
        var navigation = new Grid
        {
            ColumnDefinitions =
            {
                new ColumnDefinition(GridLength.Star),
                new ColumnDefinition(GridLength.Star)
            }, ColumnSpacing = 8
        };
        var previous = PurpleButton("PREVIOUS 10");
        previous.IsEnabled = archiveIsRemote && archiveOffset > 0;
        previous.Clicked += (_, _) => ShowArchive(true, archiveArbiterNodeId, Math.Max(0, archiveOffset - 10));
        var next = PurpleButton("NEXT 10");
        next.IsEnabled = archiveIsRemote && archive.HasMore;
        next.Clicked += (_, _) => ShowArchive(true, archiveArbiterNodeId, archiveOffset + 10);
        navigation.Add(previous, 0, 0); navigation.Add(next, 1, 0);
        screen.Content = new ScrollView
        {
            Content = new VerticalStackLayout
            {
                Padding = 16, Spacing = 10,
                Children =
                {
                    ArenaButton(),
                    new Label { Text = archiveIsRemote ? $"ARBITER ARCHIVE · {Short(archiveArbiterNodeId)}" : "MY ARCHIVE", FontSize = 20, FontAttributes = FontAttributes.Bold, TextColor = Purple },
                    rows,
                    navigation,
                    new Label { Text = status, TextColor = Colors.DimGray, FontSize = 12 }
                }
            }
        };
    }

    private async Task RequestRemoteArchivedGameAsync(ChessArchivedGame game)
    {
        var requested = await Task.Run(() => NooChessNative.RequestArchivedGame(
            programBusPath, archiveArbiterNodeId, game.GameId));
        if (!requested.Ok) { await DisplayAlert("Archive", requested.Error, "OK"); return; }
        archiveLastSequence = game.Sequence;
        pendingArchivedGameId = game.GameId;
        RenderArchive(remoteArchive, "Archived game requested. Waiting for the arbiter…");
    }

    private void ShowOfferForm()
    {
        currentGameId = null;
        showingOfferForm = true;
        showingProfileForm = false;
        screen.Content = null;

        var variant = new Picker { Title = "Chess type", ItemsSource = new[] { "Frolov", "Standard", "Fisher" } };
        variant.SelectedItem = Preferences.Default.Get("chess_offer_variant", "Frolov");
        var minutes = new Slider { Minimum = 1, Maximum = 600, Value = Preferences.Default.Get("chess_offer_minutes", 10d) };
        var increment = new Slider { Minimum = 0, Maximum = 30, Value = Preferences.Default.Get("chess_offer_increment", 5d) };
        var stake = new Slider { Minimum = 0, Maximum = 100, Value = Preferences.Default.Get("chess_offer_stake", 0d) };
        var minutesText = new Label();
        var incrementText = new Label();
        var stakeText = new Label();
        void UpdateValues()
        {
            minutesText.Text = $"Time: {Math.Round(minutes.Value):0} min";
            incrementText.Text = $"Increment: {Math.Round(increment.Value):0} sec";
            stakeText.Text = $"Stake: {Math.Round(stake.Value):0} coins";
        }
        minutes.ValueChanged += (_, _) => UpdateValues();
        increment.ValueChanged += (_, _) => UpdateValues();
        stake.ValueChanged += (_, _) => UpdateValues();
        UpdateValues();

        var create = PurpleButton("CREATE OFFER");
        create.Clicked += async (_, _) =>
        {
            create.IsEnabled = false;
            try
            {
                var selectedVariantLabel = variant.SelectedItem?.ToString() ?? "Frolov";
                var selectedVariant = selectedVariantLabel.ToLowerInvariant();
                var baseMinutes = (int)Math.Round(minutes.Value);
                var incrementSeconds = (int)Math.Round(increment.Value);
                var stakeCoins = (int)Math.Round(stake.Value);
                var result = await Task.Run(() => NooChessNative.QueueOffer(databasePath, programBusPath,
                    selectedVariant, baseMinutes, incrementSeconds, stakeCoins));
                if (!result.Ok) throw new InvalidOperationException(result.Error);
                Preferences.Default.Set("chess_offer_variant", selectedVariantLabel);
                Preferences.Default.Set("chess_offer_minutes", (double)baseMinutes);
                Preferences.Default.Set("chess_offer_increment", (double)incrementSeconds);
                Preferences.Default.Set("chess_offer_stake", (double)stakeCoins);
                ShowArena();
                arenaStatus.Text = "Offer queued for the arbiter.";
                await RefreshAsync();
            }
            catch (Exception ex)
            {
                create.IsEnabled = true;
                await DisplayAlert("Offer", ex.Message, "OK");
            }
        };

        screen.Content = new ScrollView
        {
            Content = new VerticalStackLayout
            {
                Padding = 16,
                Spacing = 12,
                Children =
                {
                    ArenaButton(),
                    new Label { Text = "NEW GAME", FontSize = 20, FontAttributes = FontAttributes.Bold, TextColor = Purple },
                    variant,
                    minutesText, minutes,
                    incrementText, increment,
                    stakeText, stake,
                    create
                }
            }
        };
    }

    private async Task RefreshAsync(bool forceNetwork = false)
    {
        if (busy) return;
        busy = true;
        try
        {
            string? networkStatus = null;
            if (forceNetwork || DateTime.UtcNow - lastNetworkRequest >= TimeSpan.FromSeconds(10))
            {
                lastNetworkRequest = DateTime.UtcNow;
                var request = await Task.Run(() => NooChessNative.RequestArenaLists(programBusPath));
                string? lookupStatus = null;
                if (request.Runtime.Ok &&
                    request.Runtime.Arbiters.Count == 0 &&
                    (forceNetwork || DateTime.UtcNow - lastArbiterLookup >= TimeSpan.FromSeconds(30)))
                {
                    lastArbiterLookup = DateTime.UtcNow;
                    var lookup = await AndroidNodeTransport.StartServiceLookupAsync("chess-arbiter/v1");
                    lookupStatus = lookup.Message;

                    // A SERVICE_LOOKUP_RESULT is published to program_services by the
                    // transport handler. Read that table again before deciding that the
                    // Chess network still has no arbiter.
                    request = await Task.Run(() => NooChessNative.RequestArenaLists(programBusPath));
                }
                if (!request.Runtime.Ok)
                    networkStatus = "Chess network: " + request.Runtime.Error;
                else if (request.Runtime.Arbiters.Count == 0)
                    networkStatus = string.IsNullOrWhiteSpace(lookupStatus)
                        ? "Chess network: no arbiter discovered yet."
                        : "Chess arbiter lookup: " + lookupStatus;
                else if (!request.Offers.Ok)
                    networkStatus = "Chess offers: " + request.Offers.Error;
                else if (!request.LiveGames.Ok)
                    networkStatus = "Live games: " + request.LiveGames.Error;
                else
                    networkStatus = string.Empty;
                networkDiagnostic = networkStatus ?? string.Empty;
            }
            string? pumpError = null;
            var pumpResults = await Task.Run(() =>
            {
                var results = new List<ChessPumpResult>();
                for (var i = 0; i < 12; i++)
                {
                    var result = NooChessNative.PumpOnce(databasePath, programBusPath);
                    if (!result.Ok)
                    {
                        pumpError = result.Error;
                        break;
                    }
                    if (!result.Processed) break;
                    results.Add(result);
                }
                return results;
            });
            foreach (var result in pumpResults) HandlePumpResult(result);
            if (showingArchive || showingProfileForm || showingOfferForm)
                return;
            if (currentGameId is null)
            {
                var localNodeId = NodeState.LoadOrCreate().NodeId;
                localProfile = await Task.Run(() =>
                    NooChessNative.ReadPlayerProfile(databasePath, localNodeId));
                if (localProfile.Ok && localProfile.Found &&
                    DateTime.UtcNow >= nextProfilePublish)
                {
                    var published = await Task.Run(() =>
                        NooChessNative.PublishPlayerProfile(databasePath, programBusPath));
                    nextProfilePublish = DateTime.UtcNow.AddMinutes(published.Ok ? 1 : 0.5);
                }
                var snapshot = await Task.Run(() => NooChessNative.ListGames(databasePath));
                RenderArena(snapshot);
                if (!string.IsNullOrWhiteSpace(pumpError))
                {
                    networkDiagnostic = "Chess messages: " + pumpError;
                    arenaStatus.Text = networkDiagnostic;
                }
                else if (!string.IsNullOrWhiteSpace(networkStatus))
                    arenaStatus.Text = networkStatus;
            }
            else
            {
                var gameId = currentGameId;
                var snapshot = viewingArchivedGame
                    ? await Task.Run(() => NooChessNative.ReadGameAt(databasePath, gameId, archiveSequence))
                    : await Task.Run(() => NooChessNative.ReadGame(databasePath, gameId));
                if (currentGameId == gameId && ShouldRenderGame(snapshot)) RenderGame(snapshot);
                else if (currentGameId == gameId) UpdateDisplayedClocks();
            }
        }
        catch (Exception ex)
        {
            if (showingArchive) RenderArchive(remoteArchive, "Chess archive: " + ex.Message);
            else if (currentGameId is null && arenaStatus is not null)
                arenaStatus.Text = "Chess database: " + ex.Message;
            else gameStatus.Text = "Chess database: " + ex.Message;
        }
        finally { busy = false; }
    }

    private void RenderArena(ChessArenaSnapshot snapshot)
    {
        if (!snapshot.Ok)
        {
            arenaStatus.Text = snapshot.Error;
            return;
        }

        var localNodeId = NodeState.LoadOrCreate().NodeId;
        arenaRows.Children.Clear();
        var ownName = localProfile.Ok && localProfile.Found
            ? Player(localProfile.Login, localProfile.Ffg, localNodeId)
            : localNodeId;
        arenaRows.Children.Add(ArenaRow("YOU", ownName, "Tap to offer a game", true, ShowOfferForm));

        ChessArenaGame? newLocalGame = null;

        foreach (var game in snapshot.Games)
        {
            var participants = $"{Player(game.WhiteLogin, game.WhiteFfg, game.WhiteNodeId)} — {Player(game.BlackLogin, game.BlackFfg, game.BlackNodeId)}";
            var action = string.Equals(game.LocalRole, "spectator", StringComparison.OrdinalIgnoreCase) ? "VIEW" : "PLAY";
            var status = string.IsNullOrWhiteSpace(game.Result)
                ? $"{game.Phase} · {game.SideToMove} to move · {Clock(game.InitialTimeMs)} + {game.IncrementMs / 1000}s"
                : $"Finished · {game.Result}";
            arenaRows.Children.Add(ArenaRow(action, participants, status, true, () => ShowGame(game.GameId)));
            if (arenaInitialized && !knownGames.Contains(game.GameId) &&
                !string.Equals(game.LocalRole, "spectator", StringComparison.OrdinalIgnoreCase))
                newLocalGame ??= game;
            knownGames.Add(game.GameId);
        }

        foreach (var offer in snapshot.Offers)
        {
            var own = string.Equals(offer.CreatorNodeId, localNodeId, StringComparison.OrdinalIgnoreCase);
            var removing = own && pendingOfferWithdrawals.Contains(offer.OfferId);
            var who = Player(offer.CreatorLogin, offer.CreatorFfg, offer.CreatorNodeId);
            var status = $"{offer.Variant} · {Clock(offer.BaseTimeMs)} + {offer.IncrementMs / 1000}s · {offer.StakeCoins} coins";
            arenaRows.Children.Add(ArenaRow(removing ? "REMOVING" : own ? "WAIT" : "PLAY", who, status, !removing,
                own ? () => _ = WithdrawOfferAsync(offer) : () => _ = AcceptOfferAsync(offer),
                own ? WaitBrown : null));
        }

        pendingOfferWithdrawals.RemoveWhere(offerId =>
            snapshot.Offers.All(offer =>
                !string.Equals(offer.OfferId, offerId, StringComparison.OrdinalIgnoreCase)));

        if (snapshot.Games.Count == 0 && snapshot.Offers.Count == 0)
            arenaRows.Children.Add(new Label { Text = "No games or open offers yet.", TextColor = Colors.DimGray, Margin = new Thickness(6, 18) });

        arenaStatus.Text = string.IsNullOrWhiteSpace(networkDiagnostic)
            ? $"{snapshot.Games.Count} game(s) · {snapshot.Offers.Count} offer(s) · node {Short(localNodeId)}"
            : networkDiagnostic;
        arenaInitialized = true;
        if (newLocalGame is not null) ShowGame(newLocalGame.GameId);
    }

    private async Task AcceptOfferAsync(ChessArenaOffer offer)
    {
        try
        {
            var result = await Task.Run(() => NooChessNative.AcceptOffer(databasePath, programBusPath, offer.OfferId));
            if (!result.Ok) throw new InvalidOperationException(result.Error);
            arenaStatus.Text = "Offer accepted. Waiting for the arbiter to create the game…";
        }
        catch (Exception ex) { await DisplayAlert("Play", ex.Message, "OK"); }
    }

    private async Task WithdrawOfferAsync(ChessArenaOffer offer)
    {
        if (!await DisplayAlert("Remove offer", "Withdraw this open game offer?", "REMOVE", "KEEP")) return;
        if (!pendingOfferWithdrawals.Add(offer.OfferId)) return;
        try
        {
            var result = await Task.Run(() => NooChessNative.WithdrawOffer(databasePath, programBusPath, offer.OfferId));
            if (!result.Ok) throw new InvalidOperationException(result.Error);
            arenaStatus.Text = "Removing offer...";
            await RefreshAsync();
            await Task.Delay(500);
            await RefreshAsync(true);
            _ = ReleasePendingWithdrawalAsync(offer.OfferId);
        }
        catch (Exception ex)
        {
            pendingOfferWithdrawals.Remove(offer.OfferId);
            await DisplayAlert("Offer", ex.Message, "OK");
        }
    }

    private async Task ReleasePendingWithdrawalAsync(string offerId)
    {
        await Task.Delay(TimeSpan.FromSeconds(30));
        if (!pendingOfferWithdrawals.Remove(offerId)) return;
        if (currentGameId is null && !showingOfferForm)
            await RefreshAsync(true);
    }

    private void RenderGame(ChessGameSnapshot game)
    {
        if (!game.Ok)
        {
            gameStatus.Text = game.Error;
            return;
        }

        lastRenderedGameState = GameRenderState(game);
        reserveSelectionBorders.Clear();
        boardSelectionBorders.Clear();

        screen.Content = null;
        gameStatus = new Label
        {
            FontSize = 12,
            TextColor = Colors.DimGray,
            HorizontalTextAlignment = TextAlignment.Center
        };
        var blackAtBottom = string.Equals(game.LocalRole, "black", StringComparison.OrdinalIgnoreCase);
        var topName = blackAtBottom
            ? Player(game.WhiteLogin, game.WhiteFfg, game.WhiteNodeId)
            : Player(game.BlackLogin, game.BlackFfg, game.BlackNodeId);
        var bottomName = blackAtBottom
            ? Player(game.BlackLogin, game.BlackFfg, game.BlackNodeId)
            : Player(game.WhiteLogin, game.WhiteFfg, game.WhiteNodeId);
        var topTime = blackAtBottom ? game.WhiteTimeMs : game.BlackTimeMs;
        var bottomTime = blackAtBottom ? game.BlackTimeMs : game.WhiteTimeMs;
        authoritativeWhiteTimeMs = game.WhiteTimeMs;
        authoritativeBlackTimeMs = game.BlackTimeMs;
        whiteClockRunning = game.WhiteClockStarted &&
            string.Equals(game.SideToMove, "white", StringComparison.OrdinalIgnoreCase) &&
            string.IsNullOrWhiteSpace(game.Result);
        blackClockRunning = game.BlackClockStarted &&
            string.Equals(game.SideToMove, "black", StringComparison.OrdinalIgnoreCase) &&
            string.IsNullOrWhiteSpace(game.Result);
        blackAtBottomForClock = blackAtBottom;
        clockBaselineTicks = Environment.TickCount64;

        if (pendingBoardSequence is not null && game.Sequence >= pendingBoardSequence.Value)
        {
            pendingBoardSequence = null;
            pendingBoardMessage = string.Empty;
        }
        var topColor = blackAtBottom ? "white" : "black";
        var bottomColor = blackAtBottom ? "black" : "white";
        var placement = string.Equals(game.Phase, "placement", StringComparison.OrdinalIgnoreCase);

        var board = BuildBoard(game, blackAtBottom);
        var record = new Label
        {
            Text = string.IsNullOrWhiteSpace(game.Journal) ? "No committed moves yet." : game.Journal,
            FontSize = 14,
            LineBreakMode = LineBreakMode.WordWrap
        };
        chatTranscript = new Label
        {
            Text = ChatText(),
            FontSize = 13,
            TextColor = Colors.DimGray,
            MinimumHeightRequest = 36
        };
        var chatEntry = new Entry { Placeholder = "Message to opponent", ReturnType = ReturnType.Send };
        var send = PurpleButton("SEND");
        var canChat = !viewingArchivedGame &&
            string.IsNullOrWhiteSpace(game.Result) &&
            !string.Equals(game.LocalRole, "spectator", StringComparison.OrdinalIgnoreCase);
        send.IsEnabled = canChat;
        async Task SendChatAsync()
        {
            var text = chatEntry.Text?.Trim() ?? string.Empty;
            if (!canChat || text.Length == 0) return;
            send.IsEnabled = false;
            try
            {
                var result = await Task.Run(() => NooChessNative.SendGameChat(
                    databasePath, programBusPath, game.GameId, text));
                if (!result.Ok) throw new InvalidOperationException(result.Error);
                lastOwnChat = $"You: {text}";
                lastOwnChatOrder = ++chatOrder;
                if (chatTranscript is not null) chatTranscript.Text = ChatText();
                chatEntry.Text = string.Empty;
            }
            catch (Exception ex) { gameStatus.Text = "Chat: " + ex.Message; }
            finally { send.IsEnabled = canChat; }
        }
        send.Clicked += async (_, _) => await SendChatAsync();
        chatEntry.Completed += async (_, _) => await SendChatAsync();
        var chatLine = new Grid
        {
            ColumnDefinitions = { new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Auto) },
            Children = { chatEntry }
        };
        chatLine.Add(send, 1, 0);

        var compactHeader = new Grid
        {
            ColumnDefinitions =
            {
                new ColumnDefinition(GridLength.Auto),
                new ColumnDefinition(GridLength.Star)
            },
            ColumnSpacing = 6,
            Children = { ArenaButton() }
        };
        var topBar = PlayerBar(topName, topTime, out topClock);
        compactHeader.Add(topBar, 1, 0);

        var content = new VerticalStackLayout
        {
            Padding = new Thickness(4, 3, 4, 24),
            Spacing = 4,
            Children =
            {
                compactHeader
            }
        };
        if (placement) content.Children.Add(BuildReserveStrip(game, topColor));
        content.Children.Add(board);
        if (placement) content.Children.Add(BuildReserveStrip(game, bottomColor));
        content.Children.Add(PlayerBar(bottomName, bottomTime, out bottomClock));
        if (viewingArchivedGame)
        {
            var navigation = new Grid
            {
                ColumnDefinitions =
                {
                    new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Star),
                    new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Star)
                }, ColumnSpacing = 4
            };
            var first = PurpleButton("|<");
            var previous = PurpleButton("<");
            var next = PurpleButton(">");
            var last = PurpleButton(">|");
            first.IsEnabled = previous.IsEnabled = archiveSequence > 0;
            next.IsEnabled = last.IsEnabled = archiveSequence < archiveLastSequence;
            first.Clicked += (_, _) => NavigateArchiveGame(0);
            previous.Clicked += (_, _) => NavigateArchiveGame(archiveSequence - 1);
            next.Clicked += (_, _) => NavigateArchiveGame(archiveSequence + 1);
            last.Clicked += (_, _) => NavigateArchiveGame(archiveLastSequence);
            navigation.Add(first, 0, 0); navigation.Add(previous, 1, 0);
            navigation.Add(next, 2, 0); navigation.Add(last, 3, 0);
            content.Children.Add(navigation);
        }
        content.Children.Add(Section("GAME RECORD", record));
        content.Children.Add(Section("CHAT", chatTranscript));
        content.Children.Add(chatLine);
        if (canChat)
        {
            var actions = new Grid
            {
                ColumnDefinitions =
                {
                    new ColumnDefinition(GridLength.Star),
                    new ColumnDefinition(GridLength.Star)
                },
                ColumnSpacing = 6
            };
            var opponentOffered = !string.IsNullOrWhiteSpace(game.PendingDrawOffer) &&
                !string.Equals(game.PendingDrawOffer, LocalColor(game), StringComparison.OrdinalIgnoreCase);
            var ownOfferPending = string.Equals(
                game.PendingDrawOffer, LocalColor(game), StringComparison.OrdinalIgnoreCase);
            var mayOffer = game.DrawOfferRight is "either" ||
                string.Equals(game.DrawOfferRight, LocalColor(game), StringComparison.OrdinalIgnoreCase);
            var draw = PurpleButton(opponentOffered ? "AGREE DRAW" :
                offerDrawWithNextMove ? "DRAW WITH NEXT MOVE" : "OFFER DRAW");
            draw.IsEnabled = opponentOffered || (!ownOfferPending && mayOffer);
            draw.Clicked += async (_, _) =>
            {
                if (opponentOffered)
                {
                    if (await DisplayAlert("Draw", "Do you confirm draw?", "YES, DRAW", "NO, REJECT"))
                        await QueueTerminalActionAsync(game, "drawagree", "Draw agreement");
                    return;
                }
                offerDrawWithNextMove = !offerDrawWithNextMove;
                RenderGame(game);
            };
            var resign = PurpleButton("RESIGN");
            resign.Clicked += async (_, _) =>
            {
                if (await DisplayAlert("Resign", "Do you give up?", "YES, RESIGN", "NO"))
                    await QueueTerminalActionAsync(game, "resign", "Resignation");
            };
            actions.Add(draw, 0, 0);
            actions.Add(resign, 1, 0);
            content.Children.Add(actions);
        }
        content.Children.Add(gameStatus);
        var regularStatus = string.IsNullOrWhiteSpace(game.Result)
            ? $"{game.Variant} · {game.Phase} · {game.SideToMove} to move · sequence {game.Sequence}"
            : $"Finished {game.Result} · sequence {game.Sequence}";
        gameStatus.Text = pendingBoardSequence is not null ? pendingBoardMessage : regularStatus;
        screen.Content = new ScrollView { Content = content };
        UpdateDisplayedClocks();
    }

    private View BuildReserveStrip(ChessGameSnapshot game, string color)
    {
        var row = new Grid
        {
            ColumnSpacing = 2,
            HeightRequest = 48,
            HorizontalOptions = LayoutOptions.Fill
        };
        for (var column = 0; column < 6; column++)
            row.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Star));
        var canSelect = !viewingArchivedGame && CanLocalPlayerAct(game) &&
            string.Equals(LocalColor(game), color, StringComparison.OrdinalIgnoreCase) &&
            pendingBoardSequence is null && !boardActionBusy;
        var counts = game.Remaining.TryGetValue(color, out var values)
            ? values
            : new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

        var pieceColumn = 0;
        foreach (var piece in new[] { "king", "queen", "rook", "bishop", "knight", "pawn" })
        {
            counts.TryGetValue(piece, out var count);
            var selected = canSelect && string.Equals(selectedReservePiece, piece, StringComparison.OrdinalIgnoreCase);
            var tile = new Grid
            {
                HeightRequest = 46,
                BackgroundColor = selected ? Color.FromArgb("#E7D8FA") : Colors.White
            };
            if (count > 0)
            {
                tile.Children.Add(new Image
                {
                    Source = $"{color}_{piece}.png",
                    Aspect = Aspect.AspectFit,
                    Margin = 1
                });
                tile.Children.Add(new Label
                {
                    Text = count.ToString(),
                    FontSize = 10,
                    FontAttributes = FontAttributes.Bold,
                    TextColor = Colors.White,
                    BackgroundColor = Purple,
                    Padding = new Thickness(3, 0),
                    HorizontalOptions = LayoutOptions.End,
                    VerticalOptions = LayoutOptions.End,
                    Margin = 3
                });
            }
            var border = new Border
            {
                Stroke = selected ? Purple : Color.FromArgb("#DFC9A7"),
                StrokeThickness = selected ? 3 : 1,
                Content = tile,
                IsEnabled = canSelect && count > 0
            };
            reserveSelectionBorders[$"{color}:{piece}"] = border;
            if (canSelect && count > 0)
            {
                var tap = new TapGestureRecognizer();
                tap.Tapped += (_, _) =>
                {
                    selectedReservePiece = piece;
                    selectedSourceSquare = null;
                    UpdateSelectionVisuals(game);
                };
                border.GestureRecognizers.Add(tap);
            }
            row.Add(border, pieceColumn++, 0);
        }
        return row;
    }

    private Grid BuildBoard(ChessGameSnapshot game, bool flipped)
    {
        var board = new Grid
        {
            HeightRequest = Math.Min(640,
                DeviceDisplay.Current.MainDisplayInfo.Width / DeviceDisplay.Current.MainDisplayInfo.Density - 20),
            HorizontalOptions = LayoutOptions.Fill,
            RowSpacing = 0,
            ColumnSpacing = 0
        };
        for (var i = 0; i < 8; i++)
        {
            board.RowDefinitions.Add(new RowDefinition(GridLength.Star));
            board.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Star));
        }

        var pieces = game.Pieces.ToDictionary(p => p.Square, StringComparer.OrdinalIgnoreCase);
        for (var row = 0; row < 8; row++)
        for (var column = 0; column < 8; column++)
        {
            var fileIndex = flipped ? 7 - column : column;
            var rank = flipped ? row + 1 : 8 - row;
            var square = $"{(char)('a' + fileIndex)}{rank}";
            var cell = new Grid { BackgroundColor = ((fileIndex + rank) & 1) == 1 ? DarkSquare : LightSquare };
            if (pieces.TryGetValue(square, out var piece))
            {
                cell.Children.Add(new Image
                {
                    Source = $"{piece.Color.ToLowerInvariant()}_{piece.Piece.ToLowerInvariant()}.png",
                    Aspect = Aspect.AspectFit,
                    Margin = 3
                });
            }
            var selected = string.Equals(square, selectedSourceSquare, StringComparison.OrdinalIgnoreCase);
            var last = string.Equals(square, game.LastSquare, StringComparison.OrdinalIgnoreCase);
            var selection = new Border
            {
                Stroke = selected ? Purple : last ? Color.FromArgb("#9C6A27") : Colors.Transparent,
                StrokeThickness = selected ? 4 : last ? 3 : 0,
                BackgroundColor = Colors.Transparent,
                InputTransparent = true
            };
            boardSelectionBorders[square] = selection;
            cell.Children.Add(selection);
            if (string.IsNullOrWhiteSpace(game.Result) &&
                !viewingArchivedGame &&
                !string.Equals(game.LocalRole, "spectator", StringComparison.OrdinalIgnoreCase))
            {
                var tap = new TapGestureRecognizer();
                tap.Tapped += (_, _) => _ = HandleSquareTapAsync(game, square);
                cell.GestureRecognizers.Add(tap);
            }
            board.Add(cell, column, row);
        }
        return board;
    }

    private async Task HandleSquareTapAsync(ChessGameSnapshot game, string square)
    {
        if (!CanLocalPlayerAct(game) || pendingBoardSequence is not null || boardActionBusy)
        {
            gameStatus.Text = pendingBoardSequence is not null
                ? pendingBoardMessage
                : $"Waiting for {game.SideToMove}.";
            return;
        }

        if (string.Equals(game.Phase, "placement", StringComparison.OrdinalIgnoreCase))
        {
            if (string.IsNullOrWhiteSpace(selectedReservePiece))
            {
                gameStatus.Text = "Select a piece in your reserve first.";
                return;
            }
            var piece = selectedReservePiece;
            await QueueBoardActionAsync(game,
                () => NooChessNative.QueuePlacement(databasePath, programBusPath,
                    game.GameId, piece, square, offerDrawWithNextMove),
                $"{piece} → {square}");
            return;
        }

        var localColor = LocalColor(game);
        var tappedPiece = game.Pieces.FirstOrDefault(item =>
            string.Equals(item.Square, square, StringComparison.OrdinalIgnoreCase));
        if (string.IsNullOrWhiteSpace(selectedSourceSquare))
        {
            if (tappedPiece is null || !string.Equals(tappedPiece.Color, localColor, StringComparison.OrdinalIgnoreCase))
            {
                gameStatus.Text = "Select one of your pieces first.";
                return;
            }
            selectedSourceSquare = square;
            selectedReservePiece = null;
            UpdateSelectionVisuals(game);
            return;
        }

        if (tappedPiece is not null && string.Equals(tappedPiece.Color, localColor, StringComparison.OrdinalIgnoreCase))
        {
            selectedSourceSquare = square;
            UpdateSelectionVisuals(game);
            return;
        }

        var source = selectedSourceSquare;
        var movingPiece = game.Pieces.FirstOrDefault(item =>
            string.Equals(item.Square, source, StringComparison.OrdinalIgnoreCase));
        if (movingPiece is null)
        {
            selectedSourceSquare = null;
            UpdateSelectionVisuals(game);
            return;
        }

        await QueueBoardActionAsync(game,
            () => NooChessNative.QueueMove(databasePath, programBusPath,
                game.GameId, source, square, movingPiece.Piece, offerDrawWithNextMove),
            $"{source} → {square}");
    }

    private async Task QueueBoardActionAsync(ChessGameSnapshot game,
        Func<ChessCommandResult> queue, string description)
    {
        boardActionBusy = true;
        try
        {
            var result = await Task.Run(queue);
            if (!result.Ok) throw new InvalidOperationException(result.Error);
            selectedReservePiece = null;
            selectedSourceSquare = null;
            offerDrawWithNextMove = false;
            pendingBoardSequence = game.Sequence + 1;
            pendingBoardMessage = $"{description} queued · waiting for arbiter sequence {pendingBoardSequence}";
            gameStatus.Text = pendingBoardMessage;
        }
        catch (Exception ex)
        {
            gameStatus.Text = "Move rejected: " + ex.Message;
        }
        finally { boardActionBusy = false; }
    }

    private bool ShouldRenderGame(ChessGameSnapshot game)
    {
        if (!game.Ok) return true;
        // Rebuilding an 8x8 MAUI visual tree every timer tick starves touch
        // handling on older phones.  Verified game state only changes on a
        // new sequence (or on a profile/clock/result update), so keep the
        // current native controls alive between those changes.
        return !string.Equals(
            lastRenderedGameState, GameRenderState(game), StringComparison.Ordinal);
    }

    private static string GameRenderState(ChessGameSnapshot game) =>
        string.Join('|',
            game.GameId,
            game.Sequence,
            game.Phase,
            game.SideToMove,
            game.Result,
            game.WhiteTimeMs,
            game.BlackTimeMs,
            game.WhiteLogin,
            game.WhiteFfg,
            game.BlackLogin,
            game.BlackFfg,
            game.PendingDrawOffer,
            game.DrawOfferRight,
            game.WhiteClockStarted,
            game.BlackClockStarted,
            game.Journal,
            game.LastSquare);

    private static string LocalColor(ChessGameSnapshot game) =>
        string.Equals(game.LocalRole, "white", StringComparison.OrdinalIgnoreCase) ? "white" :
        string.Equals(game.LocalRole, "black", StringComparison.OrdinalIgnoreCase) ? "black" : string.Empty;

    private static bool CanLocalPlayerAct(ChessGameSnapshot game) =>
        string.IsNullOrWhiteSpace(game.Result) &&
        string.Equals(LocalColor(game), game.SideToMove, StringComparison.OrdinalIgnoreCase);

    private void UpdateSelectionVisuals(ChessGameSnapshot game)
    {
        var localColor = LocalColor(game);
        foreach (var item in reserveSelectionBorders)
        {
            var selected = !string.IsNullOrWhiteSpace(selectedReservePiece) &&
                string.Equals(item.Key, $"{localColor}:{selectedReservePiece}",
                    StringComparison.OrdinalIgnoreCase);
            item.Value.Stroke = selected ? Purple : Color.FromArgb("#DFC9A7");
            item.Value.StrokeThickness = selected ? 3 : 1;
            if (item.Value.Content is Grid tile)
                tile.BackgroundColor = selected ? Color.FromArgb("#E7D8FA") : Colors.White;
        }

        foreach (var item in boardSelectionBorders)
        {
            var selected = string.Equals(item.Key, selectedSourceSquare,
                StringComparison.OrdinalIgnoreCase);
            var last = !selected && string.Equals(item.Key, game.LastSquare,
                StringComparison.OrdinalIgnoreCase);
            item.Value.Stroke = selected
                ? Purple
                : last ? Color.FromArgb("#9C6A27") : Colors.Transparent;
            item.Value.StrokeThickness = selected ? 4 : last ? 3 : 0;
        }
    }

    private void NavigateArchiveGame(ulong sequence)
    {
        archiveSequence = Math.Min(sequence, archiveLastSequence);
        lastRenderedGameState = string.Empty;
        _ = RefreshAsync();
    }

    private Button ArenaButton()
    {
        var button = PurpleButton("←");
        button.WidthRequest = 42;
        button.Padding = new Thickness(6, 3);
        button.HorizontalOptions = LayoutOptions.Start;
        button.Clicked += (_, _) =>
        {
            if (viewingArchivedGame)
                ShowArchive(archiveIsRemote, archiveArbiterNodeId, archiveOffset);
            else
            {
                ShowArena();
                _ = RefreshAsync();
            }
        };
        return button;
    }

    private static Grid PlayerBar(string player, long timeMs, out Label clock)
    {
        var name = new Label { Text = player, FontAttributes = FontAttributes.Bold, VerticalTextAlignment = TextAlignment.Center };
        clock = new Label
        {
            Text = Clock(timeMs),
            FontSize = 18,
            FontAttributes = FontAttributes.Bold,
            TextColor = Colors.White,
            BackgroundColor = Color.FromArgb("#262321"),
            Padding = new Thickness(7, 2)
        };
        var grid = new Grid
        {
            ColumnDefinitions = { new ColumnDefinition(GridLength.Star), new ColumnDefinition(GridLength.Auto) },
            Children = { name }
        };
        grid.Add(clock, 1, 0);
        return grid;
    }

    private async Task QueueTerminalActionAsync(
        ChessGameSnapshot game, string action, string description)
    {
        if (boardActionBusy || pendingBoardSequence is not null) return;
        boardActionBusy = true;
        try
        {
            var result = await Task.Run(() => NooChessNative.QueueAction(
                databasePath, programBusPath, game.GameId, action));
            if (!result.Ok) throw new InvalidOperationException(result.Error);
            pendingBoardSequence = game.Sequence + 1;
            pendingBoardMessage = $"{description} queued · waiting for arbiter";
            gameStatus.Text = pendingBoardMessage;
        }
        catch (Exception ex) { gameStatus.Text = description + ": " + ex.Message; }
        finally { boardActionBusy = false; }
    }

    private void HandlePumpResult(ChessPumpResult result)
    {
        if (!result.Processed) return;
        if (string.Equals(result.Kind, "archive-list", StringComparison.OrdinalIgnoreCase))
        {
            var archive = NooChessNative.ParseArchivePayload(result.Message);
            if (archive.Ok && string.Equals(result.PeerNodeId,
                    archiveArbiterNodeId, StringComparison.OrdinalIgnoreCase))
            {
                remoteArchive = archive;
                archiveOffset = archive.Offset;
                if (showingArchive && archiveIsRemote) RenderArchive(archive, string.Empty);
            }
            return;
        }
        if (result.Accepted && pendingArchivedGameId.Length > 0 &&
            string.Equals(result.GameId, pendingArchivedGameId, StringComparison.OrdinalIgnoreCase) &&
            ((archiveLastSequence == 0 && string.Equals(result.Kind, "archive-contract", StringComparison.OrdinalIgnoreCase)) ||
             (archiveLastSequence == result.Sequence && string.Equals(result.Kind, "event", StringComparison.OrdinalIgnoreCase))))
        {
            var gameId = pendingArchivedGameId;
            pendingArchivedGameId = string.Empty;
            ShowArchivedGame(gameId, archiveLastSequence);
            return;
        }
        if (!string.Equals(result.GameId, currentGameId, StringComparison.OrdinalIgnoreCase)) return;
        if (string.Equals(result.Kind, "game-chat", StringComparison.OrdinalIgnoreCase))
        {
            lastOpponentChat = $"{Short(result.PeerNodeId)}: {result.Message}";
            lastOpponentChatOrder = ++chatOrder;
            if (chatTranscript is not null) chatTranscript.Text = ChatText();
        }
        else if (!result.Accepted && currentGameId is not null)
        {
            pendingBoardSequence = null;
            pendingBoardMessage = string.Empty;
            if (gameStatus is not null) gameStatus.Text = "Arbiter rejected: " + result.Message;
        }
    }

    private string ChatText()
    {
        var lines = new List<(long Order, string Text)>();
        if (lastOwnChat.Length > 0) lines.Add((lastOwnChatOrder, lastOwnChat));
        if (lastOpponentChat.Length > 0) lines.Add((lastOpponentChatOrder, lastOpponentChat));
        return lines.Count == 0
            ? "No messages yet."
            : string.Join(Environment.NewLine, lines.OrderBy(line => line.Order).Select(line => line.Text));
    }

    private void UpdateDisplayedClocks()
    {
        if (topClock is null || bottomClock is null) return;
        var elapsed = Math.Max(0, Environment.TickCount64 - clockBaselineTicks);
        var white = Math.Max(0, authoritativeWhiteTimeMs - (whiteClockRunning ? elapsed : 0));
        var black = Math.Max(0, authoritativeBlackTimeMs - (blackClockRunning ? elapsed : 0));
        topClock.Text = Clock(blackAtBottomForClock ? white : black);
        bottomClock.Text = Clock(blackAtBottomForClock ? black : white);
    }

    private static Border ArenaRow(
        string action,
        string title,
        string status,
        bool enabled,
        Action? open,
        Color? actionColor = null)
    {
        var button = PurpleButton(action);
        if (actionColor is not null) button.BackgroundColor = actionColor;
        button.IsEnabled = enabled;
        if (open is not null) button.Clicked += (_, _) => open();
        var text = new VerticalStackLayout
        {
            Spacing = 2,
            Children =
            {
                new Label { Text = title, FontAttributes = FontAttributes.Bold, LineBreakMode = LineBreakMode.TailTruncation },
                new Label { Text = status, FontSize = 12, TextColor = Colors.DimGray }
            }
        };
        var grid = new Grid
        {
            ColumnDefinitions = { new ColumnDefinition(new GridLength(86)), new ColumnDefinition(GridLength.Star) },
            ColumnSpacing = 10,
            Children = { button }
        };
        grid.Add(text, 1, 0);
        return new Border
        {
            Stroke = Color.FromArgb("#DFC9A7"),
            StrokeThickness = 1,
            Padding = 8,
            BackgroundColor = Colors.White,
            Content = grid
        };
    }

    private static Border Section(string title, View content) => new()
    {
        Stroke = Color.FromArgb("#DFC9A7"),
        StrokeThickness = 1,
        Padding = 12,
        BackgroundColor = Colors.White,
        Content = new VerticalStackLayout
        {
            Spacing = 8,
            Children = { new Label { Text = title, FontAttributes = FontAttributes.Bold, TextColor = Purple }, content }
        }
    };

    private static Button PurpleButton(string text) => new()
    {
        Text = text,
        BackgroundColor = Purple,
        TextColor = Colors.White,
        FontAttributes = FontAttributes.Bold,
        CornerRadius = 6,
        Padding = new Thickness(12, 7)
    };

    private static string Player(string login, double ffG, string nodeId) =>
        string.IsNullOrWhiteSpace(login) ? Short(nodeId) : $"{login}, {ffG:0}";

    private static string Short(string value) => value.Length <= 16 ? value : value[..16] + "…";

    private static string Clock(long milliseconds)
    {
        var seconds = Math.Max(0, milliseconds) / 1000;
        return $"{seconds / 60:00}:{seconds % 60:00}";
    }
}
