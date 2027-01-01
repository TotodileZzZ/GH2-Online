// Mexe em cada opcao da janela, sem mostra-la, e confere o settings.ini:
//   teste_launcher.exe <pasta vazia> <raiz do repositorio>
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace GH2Launcher
{
    public static class Teste
    {
        static int bad, good;
        static void Is(string what, string got, string want) { if (got == want) ++good; else { ++bad; Console.WriteLine("FALHOU " + what + ": " + got + ", devia ser " + want); } }

        static IEnumerable<T> All<T>(DependencyObject at) where T : DependencyObject
        {
            foreach (object child in LogicalTreeHelper.GetChildren(at))
            {
                var d = child as DependencyObject; if (d == null) continue;
                if (d is T) yield return (T)d;
                foreach (T t in All<T>(d)) yield return t;
            }
        }

        static void Until(Func<bool> done, int ms)
        {
            DateTime end = DateTime.UtcNow.AddMilliseconds(ms);
            while (!done() && DateTime.UtcNow < end)
            {
                var push = new System.Windows.Threading.DispatcherFrame();
                System.Windows.Threading.Dispatcher.CurrentDispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Background, new Action(delegate { push.Continue = false; }));
                System.Windows.Threading.Dispatcher.PushFrame(push); System.Threading.Thread.Sleep(10);
            }
        }

        // Com o jogo de verdade do outro lado, um controle de mentira e teclas
        // mandadas daqui. So com o jogo de testes (ghc.py build).
        static void Pads(string folder, string exe)
        {
            string here = Path.Combine(folder, "GHClassic.exe"), input = Path.Combine(folder, "input.ini");
            File.Copy(exe, here, true); if (File.Exists(input)) File.Delete(input);
            var launcher = new Launcher(folder); launcher.Go("Controles");
            Func<string, string> value = id => { var i = launcher.Items.FirstOrDefault(x => x.Id == id); return i == null ? "(sem linha)" : i.Value(); };
            Action<string> press = text => All<Button>(launcher.Window).First(b => b.Content as string == text).RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
            Until(() => value("botao red") == "2", 15000); Is("teclado", value("botao red"), "2"); Is("o leitor nao e o jogo", new Game(folder) { Reader = launcher.pads.ProcessId }.Running().ToString(), "False");
            launcher.Select("botao red"); press("Trocar a tecla"); Is("espera", value("botao red"), "Aperte agora…");
            launcher.pads.Say("key", "9", "1"); Until(() => value("botao red") == "F", 4000); launcher.pads.Say("key", "9", "0");
            Is("tecla trocada", value("botao red"), "F"); Is("no input.ini", File.ReadAllText(input).Contains("\nred = key F").ToString(), "True");
            Is("marcada", launcher.Items.First(i => i.Id == "botao red").Changed().ToString(), "True");
            press("Deixar sem botão"); Until(() => value("botao red") == "Nenhum", 4000); Is("sem tecla", value("botao red"), "Nenhum");
            launcher.Select("aparelho keyboard"); All<RadioButton>(launcher.Window).First(r => r.Tag as string == "modo=pad").IsChecked = true;
            Until(() => value("aparelho keyboard").Contains("controle"), 4000); Is("modo", value("aparelho keyboard"), "● Toca como controle");
            press("Voltar os botões ao padrão"); Until(() => value("botao red") == "2" && value("aparelho keyboard").Contains("guitarra"), 4000); Is("padrao", value("botao red") + value("aparelho keyboard"), "2● Toca como guitarra");
            launcher.pads.Say("plug", "Controle", "045e", "028e", "1");
            Until(() => launcher.pads.All.Count == 2 && launcher.Items.Count(i => i.Id.StartsWith("aparelho")) == 2, 6000); Is("controle ligado", launcher.pads.All.Count.ToString(), "2");
            string id2 = "aparelho " + launcher.pads.All[0].Id; launcher.Select(id2); Until(() => value("botao green") == "LT", 3000); Is("botoes dele", value("botao green") + value("botao strum_up"), "LTDirecional ↑");
            launcher.pads.Say("hold", "Controle", "a"); Until(() => launcher.pads.All[0].Held[4] == 100, 3000); Is("acende", launcher.pads.All[0].Held[4].ToString(), "100"); launcher.pads.Say("hold", "Controle");
            Until(() => launcher.pads.All[0].Held[4] == 0, 3000);
            launcher.Select("botao red"); press("Trocar o botão"); Until(() => false, 300); launcher.pads.Say("hold", "Controle", "y"); Until(() => false, 200); launcher.pads.Say("hold", "Controle");
            Until(() => value("botao red") == "Y", 4000); Is("botao trocado", value("botao red"), "Y");
            launcher.Select("botao whammy"); press("Trocar o botão"); Until(() => false, 300); launcher.pads.Say("hold", "Controle", "rightx+"); Until(() => false, 200); launcher.pads.Say("hold", "Controle");
            Until(() => value("botao whammy").Contains("direito"), 4000); Is("alavanca trocada", value("botao whammy"), "Analógico direito →");
            launcher.pads.Say("unplug", "Controle"); Until(() => launcher.pads.All.Count == 1 && value("botao red") == "2", 5000); Is("desligado, volta ao teclado", value("botao red"), "2");
            launcher.Go("Som"); Is("fechou o leitor", launcher.pads.On.ToString(), "False");
            Is("setas e shift", string.Join(" ", new[] { Launcher.Scan(0x48, true), Launcher.Scan(0x36, false), Launcher.Scan(0x1C, false), Launcher.Scan(0x58, false), Launcher.Scan(0x39, false), Launcher.Scan(0x21, false) }.Select(n => n.ToString()).ToArray()), "82 229 40 69 44 9");
        }

        [STAThread]
        public static int Main(string[] args)
        {
            string folder = args[0], root = args[1], file = Path.Combine(folder, "settings.ini"), template = Launcher.Resource("template.ini");
            Func<string, string> get = key => new Ini(file, template).Get(key);

            // Cada nome e valor existe no jogo.
            string source = File.ReadAllText(Path.Combine(root, "src", "settings", "settings.cpp"));
            foreach (Option o in Options.Pages.Values.SelectMany(g => g).SelectMany(g => g.Options))
            {
                var m = Regex.Match(source, "\\{\"" + o.Key + "\", Type::k(\\w+), (-?\\d+), (-?\\d+), (\\d+), [^,}]+(?:, \"([^\"]*)\")?\\}");
                Is(o.Key + " existe no jogo", m.Success.ToString(), "True"); if (!m.Success) continue;
                int min = int.Parse(m.Groups[2].Value), max = int.Parse(m.Groups[3].Value), step = int.Parse(m.Groups[4].Value);
                Is(o.Key + " tipo", m.Groups[1].Value, o.Values != null && o.Values[0] == "true" && o.Values.Length == 2 ? "Bool" : o.Kind == Kind.Slider || m.Groups[5].Value == "" ? "Int" : "Choice");
                if (o.Kind == Kind.Slider) Is(o.Key + " limites", (o.Min >= min && o.Max <= max && o.Step % step == 0).ToString(), "True");
                if (o.Kind == Kind.Choice)
                {
                    foreach (string v in o.Values) Is(o.Key + " aceita " + v, (m.Groups[1].Value == "Bool" || m.Groups[1].Value == "Int" &&  int.Parse(v) >= min && int.Parse(v) <= max || m.Groups[5].Value.Split(' ').Contains(v)).ToString(), "True");
                    Is(o.Key + " mostra o padrao", o.Values.Contains(new Ini(file, template).Default(o.Key)).ToString(), "True");
                }
            }

            // Sem arquivo, num curto, no completo do jogo e num com erros de gente.
            string[] starts = { null, "# meu\r\n[online]\r\nonline_mode        = on\r\nboard_url = http://a:1 http://b:2\r\n", template,
                                "\ufeff[songs]\nfolders = D:\\#Charts; E:\\Músicas   # minhas\nmsaa=8\nmsaa = 2\nestranha = 5 # fica\n" };
            foreach (string start in starts)
            {
                if (File.Exists(file)) File.Delete(file);
                if (start != null) File.WriteAllText(file, start);
                var untouched = new Ini(file, template);
                var before = untouched.Known.ToDictionary(k => k, k => untouched.Get(k));
                var launcher = new Launcher(folder);
                foreach (string page in new[] { "Inicio", "Online", "Controles", "Musicas", "Imagem", "Som", "Partida", "Avancado" }) launcher.Go(page);
                Is("so olhar nao grava", File.Exists(file) ? File.ReadAllText(file) : "", (start ?? "").TrimStart('\ufeff'));
                foreach (var page in Options.Pages)
                {
                    launcher.Go(page.Key);
                    foreach (Option o in page.Value.SelectMany(g => g.Options))
                    {
                        launcher.Select(o.Key);
                        if (o.Kind == Kind.Choice)
                            foreach (string v in o.Values) { All<RadioButton>(launcher.Window).First(r => r.Tag as string == o.Key + "=" + v).IsChecked = true; Is(o.Key, get(o.Key), v); }
                        else
                            foreach (int v in new[] { o.Min, o.Max, o.Min + o.Step }) { All<Slider>(launcher.Window).First(s => (string)s.Tag == o.Key).Value = v; launcher.Flush(); Is(o.Key, get(o.Key), v.ToString()); }
                    }
                    foreach (Option o in page.Value.SelectMany(g => g.Options))
                    {
                        Launcher.Item item = launcher.Items.First(x => x.Id == o.Key);
                        launcher.Select(o.Key); item.Move(-1); item.Move(1); item.Reset();
                        Is(o.Key + " de volta", get(o.Key), untouched.Default(o.Key));
                        Is(o.Key + " sem marca", item.Changed().ToString(), "False");
                    }
                }
                var mine = new HashSet<string>(Options.Pages.Values.SelectMany(g => g).SelectMany(g => g.Options).Select(o => o.Key));
                foreach (var pair in before) if (!mine.Contains(pair.Key)) Is(pair.Key + " intacta", get(pair.Key), pair.Value);
                launcher.Go("Online");
                Action<string, string> type = delegate(string key, string text) { launcher.Select(key); All<TextBox>(launcher.Window).First(b => (string)b.Tag == key).Text = text; launcher.Flush(); };
                type("player_name", "josé 7"); Is("nick", get("player_name"), "JOSE 7");
                type("online_peer_ip", "192.168.1.20"); Is("ip", get("online_peer_ip"), "192.168.1.20");
                type("online_peer_ip", "192.168"); Is("ip pela metade nao entra", get("online_peer_ip"), "192.168.1.20");
                type("online_peer_ip", ""); Is("ip vazio", get("online_peer_ip"), "");
                if (File.Exists(Path.Combine(folder, "launcher.ini"))) File.Delete(Path.Combine(folder, "launcher.ini"));
                launcher = new Launcher(folder); launcher.Go("Online"); launcher.Select("board_url");
                int boards = launcher.Boards().Count; string was = get("board_url");
                Is("endereco ruim nao entra", launcher.AddBoard("a b") + "" + launcher.AddBoard("ftp://x") + launcher.Boards().Count, "FalseFalse" + boards);
                Is("servidor novo", launcher.AddBoard(" 10.0.0.5 ") + "" + launcher.Boards().Contains("http://10.0.0.5:7790"), "TrueTrue");
                Is("novo no automatico so se ja era", get("board_url"), boards > 1 ? was + " http://10.0.0.5:7790" : was);
                Is("repetido", launcher.AddBoard("10.0.0.5").ToString(), "False");
                launcher.Select("board_url"); launcher.Go("Inicio"); launcher.Go("Online"); launcher.Select("board_url");
                All<RadioButton>(launcher.Window).First(r => r.Tag as string == "board_url=http://10.0.0.5:7790").IsChecked = true; Is("um so", get("board_url"), "http://10.0.0.5:7790");
                Is("os outros ficam na lista", new Launcher(folder).Boards().Count.ToString(), (boards + 1).ToString());
                All<RadioButton>(launcher.Window).First(r => r.Tag as string == "board_url=").IsChecked = true; Is("sem ranking", get("board_url"), "");
                launcher.RemoveBoard("http://10.0.0.5:7790"); Is("tirado", launcher.Boards().Count.ToString(), boards.ToString());
                launcher.Select("online_mode"); All<RadioButton>(launcher.Window).First(r => r.Tag as string == "online_mode=off").IsChecked = true; Is("online", get("online_mode"), "off");
                launcher.Go("Imagem"); launcher.Select("rapida"); All<RadioButton>(launcher.Window).First(r => r.Tag as string == "rapida=0").IsChecked = true; Is("pc fraco", get("msaa") + get("render_scale") + get("lighting"), "175last_gen");
                launcher.Go("Musicas");
                int had = before["folders"].Split(';').Count(f => f.Trim() != "");
                launcher.AddFolder("C:\\Minhas Músicas"); launcher.AddFolder("C:\\Minhas Músicas"); launcher.AddFolder("C:\\A;B"); launcher.AddFolder("C:\\A #B");
                Is("pastas", get("folders").Split(';').Count(f => f.Trim() != "").ToString(), (had + 1).ToString());
                if (start != null && start.Contains("estranha")) Is("linha estranha", File.ReadAllText(file).Contains("estranha = 5 # fica").ToString(), "True");
                if (start == template) Is("notas do arquivo", File.ReadAllLines(file).Count(l => l.Contains("#")).ToString(), start.Split('\n').Count(l => l.Contains("#")).ToString());
            }
            if (args.Length > 2) Pads(folder, args[2]);
            Is("nick", Launcher.TidyNick("João#da Silva_é grande"), "JOAODA SILVAE");
            Console.WriteLine(good + " certos, " + bad + " errados");
            return bad == 0 ? 0 : 1;
        }
    }
}
