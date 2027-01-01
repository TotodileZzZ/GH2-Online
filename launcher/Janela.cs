// A janela: as abas a esquerda, cada opcao salva assim que muda, e JOGAR.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Threading;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace GH2Launcher
{
    public sealed partial class Launcher
    {
        static readonly string[,] Tabs = {
            { "Inicio", "Início", "" }, { "Online", "Online", "Jogue com um amigo pela rede de casa ou pelo ZeroTier, e apareça no nosso ranking." },
            { "Controles", "Controles", "Tudo o que está ligado no PC e o que cada botão faz. Aperte e veja acender." },
            { "Musicas", "Músicas", "As suas músicas do Clone Hero dentro do jogo. Ele só lê as pastas, nunca muda nada nelas." },
            { "Imagem", "Imagem", "A tela e a qualidade do desenho. Se o jogo ficar lento, comece pela escolha rápida." },
            { "Som", "Som", "Volumes, atrasos e a música do menu." },
            { "Partida", "Partida", "A pista, o que aparece na tela e o seu jeito de tocar." },
            { "Avancado", "Avançado", "Abertura, sistema e os arquivos do jogo." } };

        // Uma linha da lista: o nome, o valor de agora, e o que o painel ao lado
        // mostra dela. Move anda um valor, com as setas do teclado.
        public sealed class Item
        {
            public string Id, Title, Help = "", Group = "";
            public Func<string> Value = delegate { return ""; };
            public Func<bool> Changed = delegate { return false; };
            public Action<StackPanel> Panel = delegate { };
            public Action<int> Move = delegate { };
            public Action Reset, Picked = delegate { };
            public UIElement Mark;
            public RadioButton Row;
            public TextBlock Shown;
            public UIElement Dot;
        }

        public readonly Window Window;
        readonly Game game;
        readonly Ini ini;
        readonly string template;
        readonly Grid body;
        readonly StackPanel nav;
        readonly TextBlock status;
        readonly Button playTop;
        readonly Border running;
        readonly DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1.5) };
        List<Item> items = new List<Item>();
        StackPanel detail;
        ScrollViewer scroll;
        Item chosen;
        Button play;
        string page = "Inicio";
        bool wasRunning, placing;

        public static string Resource(string name)
        {
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name)) using (var r = new StreamReader(s)) return r.ReadToEnd();
        }

        static BitmapImage Picture(string name)
        {
            var p = new BitmapImage(); p.BeginInit(); p.StreamSource = Assembly.GetExecutingAssembly().GetManifestResourceStream(name);
            p.CacheOption = BitmapCacheOption.OnLoad; p.EndInit(); return p;
        }

        T Named<T>(string name) where T : class { return Window.FindName(name) as T; }
        Brush Res(string name) { return (Brush)Window.FindResource(name); }
        Style Look(string name) { return (Style)Window.FindResource(name); }

        public Launcher(string folder)
        {
            template = Resource("template.ini");
            game = new Game(folder);
            ini = new Ini(Path.Combine(folder, "settings.ini"), template);
            own = new Ini(Path.Combine(folder, "launcher.ini"), "[launcher]\nservidores =\n");
            pads = new Pads(Later) { Changed = PadsChanged, Live = PadsLive, Ended = PadsChanged };
            Window = (Window)XamlReader.Parse(Resource("Janela.xaml"));
            body = Named<Grid>("Body"); nav = Named<StackPanel>("Nav"); status = Named<TextBlock>("Status");
            playTop = Named<Button>("PlayTop"); running = Named<Border>("Running");
            Named<Image>("Art").Source = Picture("fundo.jpg"); Window.Icon = Picture("icon.png");
            for (int i = 0; i < Tabs.GetLength(0); ++i)
            {
                string id = Tabs[i, 0];
                var tab = new RadioButton { Content = Tabs[i, 1], Style = Look("Tab"), GroupName = "nav", Tag = id };
                tab.Checked += delegate { Show(id); };
                nav.Children.Add(tab);
            }
            playTop.Click += delegate { Play(); };
            timer.Tick += delegate { Watch(); };
            Window.Loaded += delegate { timer.Start(); };
            Window.PreviewKeyDown += Keys;
            System.Windows.Interop.ComponentDispatcher.ThreadFilterMessage += KeyMessage;
            Window.Deactivated += delegate { LetKeysGo(); };
            Window.Closed += delegate { closed = true; StopPads(); };
            Window.Closing += delegate(object s, System.ComponentModel.CancelEventArgs e) {
                if (placing) { e.Cancel = true; Say("Espere a cópia do disco terminar.", true); } };
            Window.Activated += delegate { if (!game.Running() && ini.Refresh()) Show(page); };
            Go("Inicio");
            Watch();
        }

        public void Go(string id)
        {
            foreach (RadioButton tab in nav.Children) if ((string)tab.Tag == id) tab.IsChecked = true;
        }

        void Watch()
        {
            bool now = game.Running();
            if (now && pads.On) { StopPads(); if (page == "Controles") Relay(); }
            running.Visibility = now ? Visibility.Visible : Visibility.Collapsed;
            if (detail != null) { detail.IsEnabled = !now; detail.Opacity = now ? 0.5 : 1; }
            playTop.IsEnabled = !now && !placing;
            if (play != null) play.IsEnabled = playTop.IsEnabled;
            if (wasRunning && !now) { ini.Refresh(); Show(page); }
            wasRunning = now;
        }

        void Say(string text, bool bad) { status.Text = text; status.Foreground = bad ? Res("Hot") : Res("Soft"); }

        bool Save(string key, string value) { return Save(new Dictionary<string, string> { { key, value } }); }

        // Com o jogo aberto nada e gravado: ele escreve o arquivo inteiro com o
        // que tem na memoria, e a mudanca se perderia.
        bool Save(Dictionary<string, string> values)
        {
            if (game.Running()) { Watch(); Say("Feche o jogo para mudar as opções.", true); return false; }
            try { ini.Set(values); Say("Salvo. Vale na próxima vez que abrir o jogo.", false); Update(); return true; }
            catch (UnauthorizedAccessException) { Say("O Windows não deixou gravar aqui. Mude a pasta do jogo para outro lugar, por exemplo C:\\Jogos.", true); }
            catch (Exception e) { Say("Não deu para salvar: " + e.Message, true); }
            return false;
        }

        void Play()
        {
            Flush(); StopPads();
            if (!File.Exists(game.Exe)) { Say("Não achei o GHClassic.exe. O launcher precisa ficar na mesma pasta do jogo.", true); return; }
            if (game.Disc() == null) { Go("Inicio"); Say("Falta escolher a sua ISO do Guitar Hero II.", true); return; }
            try { game.Start(""); Say("Abrindo o jogo…", false); Window.WindowState = WindowState.Minimized; }
            catch (Exception e) { Say("O jogo não abriu: " + e.Message, true); }
        }

        // ---- a pagina ----
        void ClearBody()
        {
            body.Children.Clear(); body.ColumnDefinitions.Clear(); body.RowDefinitions.Clear();
            items = new List<Item>(); detail = null; chosen = null; play = null; scroll = null; gems.Clear();
        }
        void Show(string id)
        {
            Flush();
            string last = page == id && chosen != null ? chosen.Id : null;
            page = id; ClearBody();
            if (id != "Controles") StopPads();
            bool home = id == "Inicio";
            Named<UIElement>("Cover").Visibility = home ? Visibility.Collapsed : Visibility.Visible;
            playTop.Visibility = home ? Visibility.Collapsed : Visibility.Visible;
            Say("", false);
            if (home) { Home(); return; }
            if (id == "Online") Online();
            else if (id == "Musicas") Songs();
            else if (id == "Controles") Controls();
            else
            {
                if (id == "Imagem") Presets();
                foreach (Group group in Options.Pages[id]) foreach (Option option in group.Options) Add(option, group.Title);
                if (id == "Avancado") { Files(); Two(); }
            }
            Lay(last);
        }

        TextBlock Words(string text, double size, Brush color, double below)
        {
            return new TextBlock { Text = text, FontSize = size, Foreground = color ?? Window.Foreground, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, below) };
        }

        TextBlock Over(string text)
        {
            return new TextBlock { Text = text.ToUpperInvariant(), FontFamily = (FontFamily)Window.FindResource("Head"), FontSize = 13, Foreground = Res("Hot") };
        }

        TextBlock Title(string text, double size)
        {
            return new TextBlock { Text = text, FontFamily = (FontFamily)Window.FindResource("Head"), FontWeight = FontWeights.Bold, FontSize = size, TextWrapping = TextWrapping.Wrap };
        }

        // A lista a esquerda e, a direita, o painel da linha escolhida.
        void Lay(string last)
        {
            body.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.5, GridUnitType.Star) });
            body.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star), MinWidth = 340 });
            var left = new DockPanel { Margin = new Thickness(0, 0, 28, 0) };
            var top = new StackPanel { Margin = new Thickness(4, 0, 0, 10) };
            for (int i = 0; i < Tabs.GetLength(0); ++i) if (Tabs[i, 0] == page) { top.Children.Add(Title(Tabs[i, 1], 34)); top.Children.Add(Words(Tabs[i, 2], 14.5, Res("Soft"), 0)); }
            DockPanel.SetDock(top, Dock.Top); left.Children.Add(top);
            var list = new StackPanel { Margin = new Thickness(0, 0, 10, 0) };
            scroll = new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = list, Focusable = false }; left.Children.Add(scroll);
            string group = null;
            foreach (Item each in items)
            {
                Item item = each;
                if (item.Group != group) { TextBlock over = Over(item.Group); over.Margin = new Thickness(18, group == null ? 4 : 18, 0, 6); list.Children.Add(over); group = item.Group; }
                var line = new DockPanel();
                item.Shown = new TextBlock { Foreground = Res("Soft"), TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 260 };
                item.Dot = new System.Windows.Shapes.Ellipse { Width = 7, Height = 7, Fill = Res("Hot"), Margin = new Thickness(12, 2, 9, 0), ToolTip = "Diferente do padrão" };
                DockPanel.SetDock(item.Shown, Dock.Right); DockPanel.SetDock(item.Dot, Dock.Right);
                line.Children.Add(item.Shown); line.Children.Add(item.Dot);
                if (item.Mark != null) { DockPanel.SetDock(item.Mark, Dock.Left); line.Children.Add(item.Mark); }
                line.Children.Add(new TextBlock { Text = item.Title, TextTrimming = TextTrimming.CharacterEllipsis });
                item.Row = new RadioButton { Style = Look("Row"), GroupName = "linhas", Content = line, Tag = item };
                AutomationProperties.SetName(item.Row, item.Title);
                item.Row.Checked += delegate { Choose(item); };
                item.Row.GotKeyboardFocus += delegate { item.Row.IsChecked = true; };
                list.Children.Add(item.Row);
            }
            body.Children.Add(left);
            detail = new StackPanel();
            var side = new Border { Background = new SolidColorBrush(Color.FromArgb(0xFF, 0x1F, 0x0A, 0x0C)), BorderBrush = Res("Line"), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(14), Padding = new Thickness(24, 20, 24, 20),
                Child = new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = detail, Focusable = false } };
            Grid.SetColumn(side, 1); body.Children.Add(side);
            Update();
            Item first = items.FirstOrDefault(i => i.Id == last) ?? items.First();
            first.Row.IsChecked = true;
            if (last != null) Later(delegate { first.Row.BringIntoView(); });
            wasRunning = false; Watch();
        }

        void Update()
        {
            foreach (Item i in items)
                if (i.Shown != null) { i.Shown.Text = i.Value(); i.Dot.Visibility = i.Changed() ? Visibility.Visible : Visibility.Hidden; AutomationProperties.SetItemStatus(i.Row, i.Value()); }
            if (undo != null && chosen != null) undo.Visibility = chosen.Changed() ? Visibility.Visible : Visibility.Collapsed;
        }

        Button undo;
        public void Select(string id) { foreach (Item i in items) if (i.Id == id) i.Row.IsChecked = true; }
        public IEnumerable<Item> Items { get { return items; } }

        void Choose(Item item)
        {
            Flush();
            chosen = item; undo = null;
            detail.Children.Clear();
            detail.Children.Add(Over(item.Group));
            TextBlock name = Title(item.Title, 24); name.Margin = new Thickness(0, 6, 0, 8); detail.Children.Add(name);
            if (item.Help != "") detail.Children.Add(Words(item.Help, 15, Res("Soft"), 16));
            item.Panel(detail);
            item.Picked();
            if (item.Reset != null)
            {
                var back = Do("Voltar ao padrão", delegate { item.Reset(); });
                back.Margin = new Thickness(0, 18, 0, 0); back.HorizontalAlignment = HorizontalAlignment.Left;
                back.Visibility = item.Changed() ? Visibility.Visible : Visibility.Collapsed;
                detail.Children.Add(back); undo = back;
            }
        }

        // Cima e baixo andam na lista, esquerda e direita mudam o valor.
        void Keys(object s, KeyEventArgs e)
        {
            if (chosen == null || Keyboard.FocusedElement is TextBox || Keyboard.FocusedElement is Slider) return;
            var row = Keyboard.FocusedElement as RadioButton;
            if (row == null || !(row.Tag is Item)) return;
            int at = items.IndexOf(chosen);
            if (e.Key == Key.Down && at + 1 < items.Count) items[at + 1].Row.Focus();
            else if (e.Key == Key.Up && at > 0) items[at - 1].Row.Focus();
            else if ((e.Key == Key.Left || e.Key == Key.Right) && !game.Running()) chosen.Move(e.Key == Key.Left ? -1 : 1);
            else if (e.Key != Key.Down && e.Key != Key.Up) return;
            e.Handled = true;
        }

        // ---- as opcoes ----
        Item Add(Option o, string group)
        {
            var item = new Item { Id = o.Key, Title = o.Title, Help = o.Help, Group = group };
            Func<int> index = delegate { return Array.IndexOf(o.Values, ini.Get(o.Key)); };
            item.Changed = delegate { return ini.Get(o.Key) != ini.Default(o.Key); };
            Action again = delegate { if (chosen == item) Choose(item); };
            item.Reset = delegate { Save(o.Key, ini.Default(o.Key)); again(); };
            if (o.Kind == Kind.Choice)
            {
                item.Value = delegate { int i = index(); return i < 0 ? ini.Get(o.Key) : o.Labels[i]; };
                item.Move = delegate(int way) { int to = Math.Max(0, Math.Min(o.Values.Length - 1, index() + way)); if (to != index()) { Save(o.Key, o.Values[to]); again(); } };
                item.Panel = delegate(StackPanel at) {
                    for (int i = 0; i < o.Values.Length; ++i)
                    {
                        string v = o.Values[i];
                        var line = new DockPanel();
                        if (v == ini.Default(o.Key))
                        {
                            var mark = new TextBlock { Text = "padrão", FontSize = 12.5, Foreground = Res("Soft"), VerticalAlignment = VerticalAlignment.Center };
                            DockPanel.SetDock(mark, Dock.Right); line.Children.Add(mark);
                        }
                        line.Children.Add(new TextBlock { Text = o.Labels[i] });
                        var pick = new RadioButton { Content = line, Style = Look("Pick"), GroupName = o.Key, Tag = o.Key + "=" + v, IsChecked = v == ini.Get(o.Key) };
                        AutomationProperties.SetName(pick, o.Labels[i]);
                        pick.Checked += delegate { if (!Save(o.Key, v)) again(); };
                        at.Children.Add(pick);
                    }
                };
            }
            else
            {
                Func<int> now = delegate { int n; return int.TryParse(ini.Get(o.Key), out n) || int.TryParse(ini.Default(o.Key), out n) ? n : o.Min; };
                item.Value = delegate { return now() + o.Unit; };
                item.Move = delegate(int way) { int to = Math.Max(o.Min, Math.Min(o.Max, now() + way * o.Step)); if (to != now()) { Save(o.Key, to.ToString()); again(); } };
                item.Panel = delegate(StackPanel at) {
                    TextBlock number = Title(now() + o.Unit, 38);
                    var bar = new Slider { Minimum = Math.Min(o.Min, now()), Maximum = Math.Max(o.Max, now()), TickFrequency = o.Step, IsSnapToTickEnabled = true, SmallChange = o.Step, LargeChange = o.Step, Value = now(), Tag = o.Key };
                    AutomationProperties.SetName(bar, o.Title);
                    // Grava quando a barra para, nao a cada ponto por onde ela passa.
                    bar.ValueChanged += delegate { int v = (int)Math.Round(bar.Value); number.Text = v + o.Unit; Soon(delegate { Save(o.Key, v.ToString()); }); };
                    at.Children.Add(number); at.Children.Add(bar);
                    var ends = new DockPanel();
                    var max = new TextBlock { Text = bar.Maximum + o.Unit, Foreground = Res("Soft"), FontSize = 13, HorizontalAlignment = HorizontalAlignment.Right }; DockPanel.SetDock(max, Dock.Right);
                    ends.Children.Add(max); ends.Children.Add(new TextBlock { Text = bar.Minimum + o.Unit, Foreground = Res("Soft"), FontSize = 13 });
                    at.Children.Add(ends);
                };
            }
            items.Add(item);
            return item;
        }

        DispatcherTimer rest;
        Action waiting;
        void Soon(Action keep)
        {
            if (rest == null) { rest = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(250) }; rest.Tick += delegate { Flush(); }; }
            waiting = keep; rest.Stop(); rest.Start();
        }
        // O que ainda ia ser gravado, agora: antes de jogar, de trocar de linha ou de fechar.
        public void Flush() { Action keep = waiting; waiting = null; if (rest != null) rest.Stop(); if (keep != null) keep(); }

        Button Do(string text, Action action)
        {
            var b = new Button { Content = text, HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 8) };
            b.Click += delegate { action(); };
            return b;
        }

        Button Main(string text, Action action)
        {
            Button b = Do(text, action); b.Background = Res("Hot"); b.Foreground = new SolidColorBrush(Color.FromRgb(0x1B, 0x07, 0x08)); b.FontWeight = FontWeights.SemiBold;
            return b;
        }

        // Um campo so grava o que o jogo aceita; o que falta corrigir sai embaixo.
        Item Field(string key, string group, string title, string help, string empty, Func<string, string> tidy, Func<string, string> wrong)
        {
            var item = new Item { Id = key, Title = title, Help = help, Group = group };
            item.Value = delegate { string v = ini.Get(key); return v == "" ? empty : v; };
            item.Panel = delegate(StackPanel at) {
                var box = new TextBox { Text = ini.Get(key), Tag = key, Margin = new Thickness(0, 0, 0, 10) };
                AutomationProperties.SetName(box, title);
                Action keep = delegate {
                    string value = tidy(box.Text), problem = wrong(value);
                    if (problem != null) { Say(problem, true); return; }
                    if (value != ini.Get(key)) Save(key, value);
                };
                box.TextChanged += delegate { Soon(keep); };
                box.LostKeyboardFocus += delegate { Flush(); if (wrong(tidy(box.Text)) == null) box.Text = tidy(box.Text); waiting = null; };
                box.KeyDown += delegate(object s, KeyEventArgs e) { if (e.Key == Key.Enter) { Flush(); box.Text = tidy(box.Text); Flush(); } };
                at.Children.Add(box);
            };
            items.Add(item);
            return item;
        }

        Item Action(string id, string group, string title, string help, string value, string button, Action action)
        {
            var item = new Item { Id = id, Title = title, Help = help, Group = group };
            item.Value = delegate { return value; };
            item.Panel = delegate(StackPanel at) { at.Children.Add(Main(button, action)); };
            items.Add(item);
            return item;
        }

        // As letras que o nick tem no jogo (src/ui/nick_text.h).
        public static string TidyNick(string text)
        {
            string plain = new string(text.Normalize(System.Text.NormalizationForm.FormD).ToUpperInvariant().Where(c => (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || " .!'".IndexOf(c) >= 0).ToArray());
            return (plain.Length > 14 ? plain.Substring(0, 14) : plain).Trim();
        }

        public static string WrongIp(string text)
        {
            IPAddress ip;
            return text == "" || (text.Split('.').Length == 4 && IPAddress.TryParse(text, out ip)) ? null : "Esse IP ainda não está certo. Ele tem 4 números com pontos, como 192.168.0.10.";
        }

        void Nick(string group)
        {
            Field("player_name", group, "Seu nick", "O nome que aparece no jogo e para o outro jogador. Até 14 letras, sem acento. Vazio, o jogo pergunta ao abrir.", "Perguntar ao abrir", TidyNick, delegate { return null; });
        }

        // ---- abas ----
        void Home()
        {
            var left = new StackPanel { Width = 520, HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Center };
            TextBlock over = Over("Guitar Hero II"); over.FontSize = 18; left.Children.Add(over);
            left.Children.Add(Title("Classic", 92));
            left.Children.Add(Words("by TotodileZ", 18, Res("Soft"), 26));
            string disc = game.Disc();
            bool here = File.Exists(game.Exe);
            var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 30) };
            play = Main(here && disc == null ? "Escolher a sua ISO…" : "▶  Jogar", delegate { if (here && disc == null) ChooseDisc(); else Play(); });
            play.FontSize = 22; play.Padding = new Thickness(38, 14, 38, 14); play.Margin = new Thickness(0, 0, 12, 0);
            row.Children.Add(play);
            Button quit = Do("Sair", delegate { Window.Close(); }); quit.Margin = new Thickness(0); quit.Padding = new Thickness(24, 14, 24, 14); row.Children.Add(quit);
            left.Children.Add(row);
            int folders = FolderList().Count;
            string nick = ini.Get("player_name");
            var cards = new System.Windows.Controls.Primitives.UniformGrid { Columns = 2, Margin = new Thickness(-5, 0, -5, 0) };
            cards.Children.Add(CardTo("Disco", !here ? "Falta o GHClassic.exe" : disc != null ? "Pronto para jogar" : "Falta a sua ISO", !here ? "Ponha o launcher na pasta do jogo" : disc != null ? Path.GetFileName(disc) : "PS2, americana (SLUS-21447)", null));
            cards.Children.Add(CardTo("Online", ini.Get("online_mode") == "off" ? "Desligado" : "Ligado", nick == "" ? "Sem nick guardado" : nick, "Online"));
            cards.Children.Add(CardTo("Músicas", folders == 0 ? "Só as do jogo" : folders == 1 ? "1 pasta sua" : folders + " pastas suas", folders == 0 ? "Clique para adicionar as suas" : "Clique para ver", "Musicas"));
            cards.Children.Add(CardTo("Imagem", ini.Get("render_scale") + "% · " + (ini.Get("msaa") == "1" ? "sem suavizar" : ini.Get("msaa") + "x"), ini.Get("fullscreen") == "true" ? "Tela cheia" : "Em janela", "Imagem"));
            left.Children.Add(cards);
            body.Children.Add(new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = left, Focusable = false });
            wasRunning = false; Watch();
        }

        UIElement CardTo(string over, string big, string small, string to)
        {
            var words = new StackPanel();
            words.Children.Add(Over(over));
            words.Children.Add(new TextBlock { Text = big, FontSize = 17, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis, Margin = new Thickness(0, 3, 0, 1) });
            words.Children.Add(new TextBlock { Text = small, FontSize = 13, Foreground = Res("Soft"), TextTrimming = TextTrimming.CharacterEllipsis });
            var card = new Color(); card = Color.FromArgb(0xE6, 0x2A, 0x10, 0x12);
            if (to == null) return new Border { Background = new SolidColorBrush(card), CornerRadius = new CornerRadius(8), Padding = new Thickness(16, 12, 16, 12), Margin = new Thickness(5), Child = words };
            var b = new Button { Content = words, HorizontalContentAlignment = HorizontalAlignment.Left, Background = new SolidColorBrush(card), Padding = new Thickness(16, 12, 16, 12), Margin = new Thickness(5) };
            AutomationProperties.SetName(b, over + ": " + big);
            b.Click += delegate { Go(to); };
            return b;
        }

        void ChooseDisc()
        {
            var ask = new Microsoft.Win32.OpenFileDialog { Title = "Escolha a sua ISO do Guitar Hero II de PS2", Filter = "Imagem do disco (*.iso;*.chd;*.bin)|*.iso;*.chd;*.bin" };
            if (ask.ShowDialog(Window) != true) return;
            string file = ask.FileName;
            try { if (!Game.RightDisc(file)) { Say("Essa não é a ISO americana original do Guitar Hero II (SLUS-21447).", true); return; } }
            catch (Exception e) { Say("Não consegui ler esse arquivo: " + e.Message, true); return; }
            placing = true; Watch(); Say("Preparando o disco…", false);
            Work(delegate {
                int last = -1;
                game.PlaceDisc(file, delegate(int p) { if (p != last) { last = p; Later(delegate { Say("Copiando o disco… " + p + "%", false); }); } });
                return null;
            }, delegate(string answer, Exception e) {
                placing = false; Show(page);
                Say(e == null ? "Disco pronto. É só apertar Jogar." : "Não deu para copiar o disco: " + e.Message, e != null);
            });
        }

        void Later(Action action) { Window.Dispatcher.BeginInvoke(action); }

        void Work(Func<string> work, Action<string, Exception> done)
        {
            new Thread(delegate() {
                string answer = null; Exception error = null;
                try { answer = work(); } catch (Exception e) { error = e; }
                Later(delegate { done(answer, error); });
            }) { IsBackground = true }.Start();
        }

        void Online()
        {
            const string friend = "Jogar com um amigo", lost = "Se um não achar o outro", board = "Ranking";
            Item on = Add(Options.On("online_mode", "Online", "No jogo, entre em MULTIPLAYER: um escolhe ser o host e o outro entra como cliente. Os dois precisam da mesma versão.", "on", "off"), friend);
            on.Reset = null; on.Changed = delegate { return false; };
            Nick(friend);
            Item ip = Field("online_peer_ip", lost, "IP do seu amigo", "No mesmo Wi-Fi o jogo acha sozinho. Cada um na sua casa, os dois precisam estar na mesma rede do ZeroTier. Se a lista continuar vazia, cada um escreve aqui o IP do outro.", "Achar sozinho", delegate(string t) { return t.Trim(); }, WrongIp);
            var mine = new Item { Id = "meu_ip", Group = lost, Title = "Seu IP para passar a ele", Help = "Cada um na sua casa, passe o do ZeroTier. No mesmo Wi-Fi, o da rede de casa." };
            var all = Game.Addresses();
            mine.Value = delegate { return all.Count == 0 ? "Sem rede" : all[0].Value; };
            mine.Panel = delegate(StackPanel at) {
                foreach (var each in all)
                {
                    string address = each.Value;
                    at.Children.Add(Words(each.Key, 13, Res("Soft"), 0)); at.Children.Add(Title(address, 24));
                    Button copy = Do("Copiar", delegate { try { Clipboard.SetText(address); Say("IP copiado: " + address, false); } catch (Exception) { Say("Não deu para copiar. O IP é " + address, true); } });
                    copy.Margin = new Thickness(0, 6, 0, 16); at.Children.Add(copy);
                }
            };
            items.Add(mine);

            Ranking(board);
        }

        void Two()
        {
            Action("dois", "Para testes", "Dois jogos neste PC", "Para testar o online sozinho. Abre duas janelas que se acham sozinhas. A janela 1 usa o teclado e a janela 2, o controle.", "", "Abrir os dois", delegate {
                if (!File.Exists(game.Exe) || game.Disc() == null) { Play(); return; }
                try
                {
                    game.PrepareTwo(ini, template); game.StartTwo(1);
                    var second = new DispatcherTimer { Interval = TimeSpan.FromSeconds(3) };
                    second.Tick += delegate { second.Stop(); try { game.StartTwo(2); } catch (Exception e) { Say("O segundo jogo não abriu: " + e.Message, true); } };
                    second.Start(); Say("Abrindo os dois jogos…", false);
                }
                catch (Exception e) { Say("Não deu para abrir: " + e.Message, true); }
            });
        }

        List<string> FolderList() { return ini.Get("folders").Split(';').Select(f => f.Trim()).Where(f => f != "").ToList(); }

        public void AddFolder(string folder)
        {
            var all = FolderList();
            if (folder.Contains(";") || folder.Contains(" #")) { Say("O jogo não aceita pasta com \";\" ou \" #\" no nome. Mude o nome dela e tente de novo.", true); return; }
            if (all.Contains(folder, StringComparer.OrdinalIgnoreCase)) { Say("Essa pasta já está na lista.", true); return; }
            all.Add(folder);
            if (!Save("folders", string.Join("; ", all.ToArray()))) return;
            Show(page); Select("pasta " + folder); Say("Pasta adicionada. Na primeira vez, a lista do jogo demora um pouco para completar.", false);
        }

        void Songs()
        {
            const string mine = "Suas pastas";
            foreach (string each in FolderList())
            {
                string folder = each, count = "Contando…";
                var item = new Item { Id = "pasta " + folder, Title = Path.GetFileName(folder.TrimEnd('\\', '/')), Help = folder, Group = mine };
                if (item.Title == "") item.Title = folder;
                item.Value = delegate { return count; };
                item.Panel = delegate(StackPanel at) {
                    at.Children.Add(Title(count, 24));
                    Button open = Do("Abrir a pasta", delegate { Open(folder); }); open.Margin = new Thickness(0, 14, 0, 8); at.Children.Add(open);
                    at.Children.Add(Do("Tirar da lista", delegate {
                        if (Save("folders", string.Join("; ", FolderList().Where(f => f != folder).ToArray()))) { Show(page); Say("Pasta tirada da lista. As músicas continuam no seu PC.", false); } }));
                };
                items.Add(item);
                if (!Directory.Exists(folder)) { count = "Não achei a pasta"; item.Help = folder + "\n\nSe ela fica num HD externo, ligue o HD."; continue; }
                Work(delegate { return Game.CountSongs(folder).ToString(); }, delegate(string n, Exception e) {
                    count = n == "0" ? "Nenhuma música" : n == "1" ? "1 música" : n + " músicas"; Update(); if (chosen == item) Choose(item); });
            }
            Action("adicionar", mine, "Adicionar uma pasta", "Escolha a pasta onde estão as suas músicas do Clone Hero. As pastas de dentro dela entram junto.", "+", "Escolher a pasta…", delegate {
                using (var ask = new System.Windows.Forms.FolderBrowserDialog { Description = "Escolha a pasta das músicas", ShowNewFolderButton = false })
                    if (ask.ShowDialog() == System.Windows.Forms.DialogResult.OK) AddFolder(ask.SelectedPath);
            });
            items.Add(new Item { Id = "onde", Title = "Onde elas ficam no jogo", Group = "No jogo", Help = "1. Entre no Quickplay.\n\n2. Na lista de músicas, segure o AMARELO: Y no controle ou 3 no teclado.\n\n3. Com ele segurado, desça até \"custom\" e solte." });
            Add(Options.On("show_duplicates", "Mostrar músicas repetidas", "Desligado, aparece só uma de cada."), "No jogo");
        }

        static readonly string[] PresetKeys = { "msaa", "render_scale", "high_detail", "depth_of_field", "lighting", "temporal_aa" };
        static readonly string[,] PresetValues = {
            { "PC fraco", "1", "75", "false", "false", "last_gen", "false" }, { "Recomendado", "4", "100", "true", "true", "next_gen", "false" }, { "PC forte", "8", "150", "true", "true", "next_gen", "false" } };

        int PresetNow()
        {
            for (int p = 0; p < 3; ++p) { int same = 0; for (int k = 0; k < PresetKeys.Length; ++k) if (ini.Get(PresetKeys[k]) == PresetValues[p, k + 1]) ++same; if (same == PresetKeys.Length) return p; }
            return -1;
        }

        void Presets()
        {
            var item = new Item { Id = "rapida", Title = "Escolha rápida", Group = "Qualidade de uma vez", Help = "Ajusta toda a parte de qualidade de uma vez. Depois você ainda pode mudar cada opção." };
            item.Value = delegate { int p = PresetNow(); return p < 0 ? "Do seu jeito" : PresetValues[p, 0]; };
            Action<int> put = delegate(int p) {
                var values = new Dictionary<string, string>();
                for (int k = 0; k < PresetKeys.Length; ++k) values[PresetKeys[k]] = PresetValues[p, k + 1];
                if (!Save(values)) Choose(item);
            };
            item.Move = delegate(int way) { put(Math.Max(0, Math.Min(2, PresetNow() < 0 ? 1 : PresetNow() + way))); Choose(item); };
            item.Panel = delegate(StackPanel at) {
                for (int i = 0; i < 3; ++i)
                {
                    int p = i;
                    var pick = new RadioButton { Content = PresetValues[p, 0], Style = Look("Pick"), GroupName = "rapida", Tag = "rapida=" + p, IsChecked = PresetNow() == p };
                    pick.Checked += delegate { put(p); };
                    at.Children.Add(pick);
                }
            };
            items.Add(item);
        }

        void Files()
        {
            const string files = "Arquivos";
            Action("pasta", files, "Pasta do jogo", "Onde ficam o jogo, os seus recordes e as opções.", "", "Abrir a pasta", delegate { Open(game.Folder); });
            string log = Path.Combine(game.Folder, "GHClassic.log");
            if (File.Exists(log)) Action("registro", files, "Registro da última vez", "Ajuda a descobrir um erro. Mostra o seu nick e os seus IPs: pense nisso antes de mandar para alguém.", "", "Abrir o registro", delegate { Open(log); });
        }

        void Open(string what) { try { System.Diagnostics.Process.Start(what); } catch (Exception e) { Say("Não deu para abrir: " + e.Message, true); } }

        [STAThread]
        public static int Main(string[] args)
        {
            string here = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
            try
            {
                // --foto <aba> <saida.png> [pasta]: a janela desenhada num arquivo, sem abrir.
                if (args.Length >= 3 && args[0] == "--foto")
                {
                    var shot = new Launcher(args.Length > 3 ? args[3] : here);
                    string[] at = args[1].Split(':');
                    shot.Go(at[0]); if (at.Length > 1) shot.Select(at[1]);
                    Photo(shot.Window, args[2]);
                    return 0;
                }
                var app = new Application();
                app.DispatcherUnhandledException += delegate(object s, DispatcherUnhandledExceptionEventArgs e) {
                    e.Handled = true; MessageBox.Show(e.Exception.Message, "Guitar Hero II Classic", MessageBoxButton.OK, MessageBoxImage.Error); };
                var launcher = new Launcher(here);
                launcher.Window.Closing += delegate { launcher.Flush(); };
                app.Run(launcher.Window);
                return 0;
            }
            catch (Exception e)
            {
                if (args.Length > 0) { Console.Error.WriteLine(e); return 1; }
                MessageBox.Show("O launcher não abriu: " + e.Message, "Guitar Hero II Classic", MessageBoxButton.OK, MessageBoxImage.Error);
                return 1;
            }
        }

        static void Photo(Window window, string file)
        {
            var inside = (FrameworkElement)window.Content;
            window.Content = null;
            // O conteudo sai da janela: leva junto o que herdava dela.
            var frame = new Border { Child = inside, Background = window.Background, Width = 1180, Height = 740, Resources = window.Resources, UseLayoutRounding = true };
            TextElement.SetForeground(frame, window.Foreground); TextElement.SetFontFamily(frame, window.FontFamily); TextElement.SetFontSize(frame, window.FontSize);
            var until = DateTime.UtcNow.AddSeconds(2);
            while (DateTime.UtcNow < until)
            {
                var push = new DispatcherFrame();
                window.Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(delegate { push.Continue = false; }));
                Dispatcher.PushFrame(push); Thread.Sleep(20);
            }
            frame.Measure(new Size(1180, 740)); frame.Arrange(new Rect(0, 0, 1180, 740)); frame.UpdateLayout();
            var picture = new RenderTargetBitmap(1180, 740, 96, 96, PixelFormats.Pbgra32); picture.Render(frame);
            var png = new PngBitmapEncoder(); png.Frames.Add(BitmapFrame.Create(picture));
            using (var s = File.Create(file)) png.Save(s);
        }
    }
}
