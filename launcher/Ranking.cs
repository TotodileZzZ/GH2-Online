// Os servidores de ranking: a lista e do launcher (launcher.ini), e o
// escolhido, ou todos no automatico, vai para o board_url do jogo.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;

namespace GH2Launcher
{
    public sealed partial class Launcher
    {
        readonly Ini own;
        readonly Dictionary<string, string> answers = new Dictionary<string, string>();

        static List<string> Urls(string text) { return text.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries).ToList(); }

        // Os da lista e os que o settings.ini ja tinha.
        public List<string> Boards() { return Urls(own.Get("servidores")).Union(Urls(ini.Get("board_url"))).ToList(); }

        // "192.168.0.10" ja basta: http e a porta 7790 entram sozinhos.
        public static string TidyBoard(string text)
        {
            text = text.Trim().TrimEnd('/');
            if (text == "" || text.Contains(" ") || text.Contains("#")) return null;
            if (!text.Contains("://")) text = "http://" + text + (text.Contains(":") ? "" : ":7790");
            Uri uri;
            return Uri.TryCreate(text, UriKind.Absolute, out uri) && (uri.Scheme == "http" || uri.Scheme == "https") && uri.Host != "" && !uri.Host.StartsWith(".") ? text : null;
        }

        static string Short(string url) { return url.Replace("http://", ""); }

        bool Auto() { return Urls(ini.Get("board_url")).Count > 1; }

        bool Keep(List<string> all, string chosen)
        {
            if (!Save("board_url", chosen)) return false;
            try { own.Set("servidores", string.Join(" ", all.ToArray())); return true; }
            catch (Exception e) { Say("Não deu para guardar a lista: " + e.Message, true); return false; }
        }

        public bool AddBoard(string text)
        {
            string url = TidyBoard(text);
            var all = Boards();
            if (url == null) { Say("Esse endereço não está certo. Pode ser só o IP, como 192.168.0.10.", true); return false; }
            if (all.Contains(url)) { Say("Esse servidor já está na lista.", true); return false; }
            bool auto = Auto(); string now = ini.Get("board_url");
            all.Add(url);
            if (!Keep(all, auto ? string.Join(" ", all.ToArray()) : now)) return false;
            Say("Servidor adicionado. Para usar, marque ele na lista.", false); Test(url);
            return true;
        }

        public void RemoveBoard(string url)
        {
            var now = Urls(ini.Get("board_url")); now.Remove(url);
            var all = Boards(); all.Remove(url);
            if (Keep(all, string.Join(" ", now.ToArray()))) Say("Servidor tirado da lista.", false);
        }

        void Test(string url)
        {
            answers[url] = "Testando…"; Board();
            Work(delegate { return Game.Board(url); }, delegate(string found, Exception e) { answers[url] = found != null ? "✓ Respondeu" : "Não respondeu"; Board(); });
        }

        // O painel de novo, sem perder o que esta sendo digitado.
        void Board()
        {
            if (chosen == null || chosen.Id != "board_url") return;
            TextBox box = boardBox; string typed = box == null ? "" : box.Text; bool focus = box != null && box.IsKeyboardFocused; int at = box == null ? 0 : box.CaretIndex;
            Choose(chosen); Update();
            boardBox.Text = typed; if (focus) { boardBox.Focus(); boardBox.CaretIndex = at; }
        }

        TextBox boardBox;
        void Ranking(string group)
        {
            var item = new Item { Id = "board_url", Title = "Servidor do ranking", Group = group, Help = "Escolha em qual ranking as suas notas entram. Ao trocar de servidor, entre de novo com SIGN IN no seu perfil, dentro do jogo." };
            item.Value = delegate { var now = Urls(ini.Get("board_url")); return now.Count == 0 ? "Sem ranking" : now.Count > 1 ? "Automático" : Short(now[0]); };
            item.Panel = delegate(StackPanel at) {
                at.Children.Add(Words("Adicionar outro servidor", 14, Res("Soft"), 5));
                var line = new DockPanel { Margin = new Thickness(0, 0, 0, 18) };
                var box = boardBox = new TextBox { Tag = "servidor" };
                System.Windows.Automation.AutomationProperties.SetName(box, "Endereço do novo servidor");
                Action add = delegate { if (AddBoard(box.Text)) { boardBox.Text = ""; } };
                Button plus = Main("Adicionar", add); plus.Margin = new Thickness(8, 0, 0, 0); DockPanel.SetDock(plus, Dock.Right);
                box.KeyDown += delegate(object s, System.Windows.Input.KeyEventArgs e) { if (e.Key == System.Windows.Input.Key.Enter) add(); };
                line.Children.Add(plus); line.Children.Add(box); at.Children.Add(line);

                var all = Boards(); string now = ini.Get("board_url");
                Action<string, string, string, bool, UIElement> pick = delegate(string title, string small, string value, bool on, UIElement side) {
                    var text = new StackPanel { Margin = new Thickness(0, 2, 0, 2) };
                    text.Children.Add(new TextBlock { Text = title, TextTrimming = TextTrimming.CharacterEllipsis });
                    text.Children.Add(new TextBlock { Text = small, FontSize = 13, Foreground = small.StartsWith("✓") ? new System.Windows.Media.SolidColorBrush(System.Windows.Media.Color.FromRgb(0x7F, 0xD8, 0x8A)) : Res("Soft") });
                    var radio = new RadioButton { Content = text, Style = Look("Pick"), GroupName = "servidores", Tag = "board_url=" + value, IsChecked = on, MinHeight = 52 };
                    System.Windows.Automation.AutomationProperties.SetName(radio, title);
                    radio.Checked += delegate { if (!Keep(all, value)) Later(Board); };
                    var row = new DockPanel();
                    if (side != null) { DockPanel.SetDock(side, Dock.Right); row.Children.Add(side); }
                    row.Children.Add(radio); at.Children.Add(row);
                };
                if (all.Count > 1) pick("Automático", "Usa o primeiro da lista que responder", string.Join(" ", all.ToArray()), Auto(), null);
                foreach (string each in all)
                {
                    string url = each, said; if (!answers.TryGetValue(url, out said)) said = "Ainda não testado";
                    Button drop = Do("✕", delegate { RemoveBoard(url); Board(); }); drop.Padding = new Thickness(11, 7, 11, 7); drop.Margin = new Thickness(8, 5, 0, 5); drop.ToolTip = "Tirar da lista";
                    System.Windows.Automation.AutomationProperties.SetName(drop, "Tirar " + Short(url));
                    pick(Short(url), said, url, now == url, drop);
                }
                pick("Sem ranking", "As notas ficam só neste PC", "", now == "", null);
                if (all.Count > 0) { Button test = Do(all.Count > 1 ? "Testar todos" : "Testar", delegate { foreach (string url in Boards()) Test(url); }); test.Margin = new Thickness(0, 14, 0, 0); at.Children.Add(test); }
            };
            item.Picked = delegate { if (Window.IsVisible && Boards().Any(u => !answers.ContainsKey(u))) foreach (string url in Boards().Where(u => !answers.ContainsKey(u)).ToList()) Test(url); };
            items.Add(item);
        }
    }
}
