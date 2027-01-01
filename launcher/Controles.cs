// A aba Controles. Quem ve os aparelhos, le os botoes e grava o input.ini e o
// proprio jogo, aberto sem janela (GHClassic.exe --controls,
// src/host/controls_pipe.cpp): o que aparece aqui e o que ele usa.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Shapes;

namespace GH2Launcher
{
    public sealed class Pad
    {
        public string Id, Kind, Mode, Label, Changed;
        public int Number;
        public string[] Controls;
        public int[] Held = new int[11];
        public bool Keyboard { get { return Kind == "keyboard"; } }
    }

    // A conversa com o jogo. Changed, Live e Ended chegam na linha de quem leu.
    public sealed class Pads
    {
        Process process;
        List<Pad> coming = new List<Pad>();
        public List<Pad> All = new List<Pad>();
        public bool Binding, Listed;
        public Action Changed = delegate { }, Live = delegate { }, Ended = delegate { };
        readonly Action<Action> post;

        public Pads(Action<Action> post) { this.post = post; }
        public bool On { get { return process != null; } }
        public int ProcessId { get { return process == null ? 0 : process.Id; } }

        public void Start(string exe, string folder)
        {
            if (process != null) return;
            var p = new Process { StartInfo = new ProcessStartInfo(exe, "--data \"" + System.IO.Path.Combine(folder, ".") + "\" --controls") { WorkingDirectory = folder, UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardInput = true, RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8 } };
            p.Start();
            process = p; Listed = false; Binding = false;
            new Thread(delegate() {
                try { for (string line; (line = p.StandardOutput.ReadLine()) != null; ) { string l = line; post(delegate { if (process == p) Heard(l); }); } } catch (Exception) { }
                post(delegate { if (process == p) { process = null; All = new List<Pad>(); Ended(); } });
            }) { IsBackground = true }.Start();
        }

        public void Stop()
        {
            Process p = process; process = null;
            if (p == null) return;
            All = new List<Pad>(); coming = new List<Pad>();
            try { p.StandardInput.Close(); if (!p.WaitForExit(1500)) p.Kill(); } catch (Exception) { }
            p.Dispose();
        }

        public void Say(params string[] words)
        {
            if (process == null) return;
            try
            {
                byte[] line = new UTF8Encoding(false).GetBytes(string.Join("\t", words) + "\n");
                process.StandardInput.BaseStream.Write(line, 0, line.Length); process.StandardInput.BaseStream.Flush();
            }
            catch (Exception) { }
        }

        void Heard(string line)
        {
            string[] f = line.Split('\t');
            if (f[0] == "device" && f.Length == 18)
                coming.Add(new Pad { Id = f[1], Kind = f[2], Mode = f[3], Label = f[4], Number = int.Parse(f[5]), Changed = f[6], Controls = f.Skip(7).ToArray() });
            else if (f[0] == "end")
            {
                foreach (Pad p in coming) { Pad was = All.FirstOrDefault(a => a.Id == p.Id); if (was != null) p.Held = was.Held; }
                All = coming; coming = new List<Pad>(); Listed = true; Changed();
            }
            else if (f[0] == "held" && f.Length == 13)
            {
                Pad p = All.FirstOrDefault(a => a.Id == f[1]);
                if (p != null) { p.Held = f.Skip(2).Select(int.Parse).ToArray(); Live(); }
            }
            else if (f[0] == "binding") { bool now = f[1] == "1"; if (now != Binding) { Binding = now; Changed(); } }
        }
    }

    public sealed partial class Launcher
    {
        static readonly string[,] Actions = {
            { "green", "Verde", "#3FA34D", "" }, { "red", "Vermelho", "#E0392B", "" }, { "yellow", "Amarelo", "#F2C52C", "" },
            { "blue", "Azul", "#3B7DD8", "" }, { "orange", "Laranja", "#F28A22", "" },
            { "strum_up", "Palhetar para cima", "#F7EFEC", "Só vale na música quando o aparelho toca como guitarra." },
            { "strum_down", "Palhetar para baixo", "#F7EFEC", "Só vale na música quando o aparelho toca como guitarra." },
            { "start", "Start", "#F7EFEC", "Pausa a música. No online, segurar desiste dela." },
            { "star_power", "Star Power", "#7FD6F5", "Liga o Star Power com um botão." },
            { "tilt", "Inclinar a guitarra", "#7FD6F5", "Também liga o Star Power. Nas guitarras, é levantar o braço." },
            { "whammy", "Alavanca", "#F7EFEC", "Entorta as notas longas. Num controle, costuma ser um analógico." } };

        public readonly Pads pads;
        string pad;      // o aparelho mostrado
        string asking;   // a acao que espera um botao
        readonly HashSet<int> keysDown = new HashSet<int>();
        readonly List<Ellipse[]> gems = new List<Ellipse[]>();

        Pad Shown { get { return pads.All.FirstOrDefault(p => p.Id == pad) ?? pads.All.FirstOrDefault(); } }

        static string PadName(Pad p) { return p.Keyboard ? "Teclado" : p.Label + (p.Number > 0 ? " " + p.Number : ""); }

        // Como o jogo chama um botao, em portugues.
        public static string ControlName(string text)
        {
            if (text == "") return "Nenhum";
            return string.Join(" ou ", text.Split(new[] { " / " }, StringSplitOptions.None).Select(OneControl).ToArray());
        }

        static string OneControl(string c)
        {
            var whole = new Dictionary<string, string> { { "Up", "Seta ↑" }, { "Down", "Seta ↓" }, { "Left", "Seta ←" }, { "Right", "Seta →" }, { "Return", "Enter" }, { "Space", "Espaço" },
                { "Right Shift", "Shift direito" }, { "Left Shift", "Shift esquerdo" }, { "Right Ctrl", "Ctrl direito" }, { "Left Ctrl", "Ctrl esquerdo" }, { "Right Alt", "Alt direito" }, { "Left Alt", "Alt esquerdo" },
                { "Cross", "X" }, { "Circle", "Bolinha" }, { "Square", "Quadrado" }, { "Triangle", "Triângulo" } };
            string w; if (whole.TryGetValue(c, out w)) return w;
            foreach (var part in new[] { new[] { "D-pad ", "Direcional " }, new[] { "L Stick ", "Analógico esquerdo " }, new[] { "R Stick ", "Analógico direito " }, new[] { "Button ", "Botão " }, new[] { "Axis ", "Eixo " }, new[] { "Keypad ", "Numérico " } })
                if (c.StartsWith(part[0]))
                    return part[1] + c.Substring(part[0].Length).Replace("Up", "↑").Replace("Down", "↓").Replace("Left", "←").Replace("Right", "→");
            return c;
        }

        void StartPads()
        {
            if (closed || pads.On || game.Running() || !File.Exists(game.Exe) || new FileInfo(game.Exe).Length == 0) return;
            try { pads.Start(game.Exe, game.Folder); game.Reader = pads.ProcessId; } catch (Exception e) { Say("Não consegui ler os controles: " + e.Message, true); }
        }

        void StopPads() { asking = null; keysDown.Clear(); pads.Stop(); game.Reader = 0; }
        bool closed;

        void PadsChanged()
        {
            if (page != "Controles") return;
            if (!pads.Binding && asking != null) { asking = null; Say("Salvo. Vale na próxima vez que abrir o jogo.", false); }
            Relay();
        }

        // A aba de novo, na mesma linha e na mesma altura.
        void Relay()
        {
            string last = chosen == null ? null : chosen.Id;
            bool focus = chosen != null && chosen.Row.IsKeyboardFocused;
            double at = scroll == null ? 0 : scroll.VerticalOffset;
            string said = status.Text; Brush color = status.Foreground;
            Flush(); ClearBody(); Controls(); Lay(last);
            if (scroll != null) scroll.ScrollToVerticalOffset(at);
            if (focus && chosen != null) chosen.Row.Focus();
            status.Text = said; status.Foreground = color;
        }

        Ellipse Gem(int action, double size)
        {
            Brush color = (Brush)new BrushConverter().ConvertFromString(Actions[action, 2]);
            return new Ellipse { Width = size, Height = size, Stroke = color, StrokeThickness = size / 7, Tag = action, Fill = Brushes.Transparent };
        }

        void PadsLive()
        {
            Pad p = Shown;
            if (page != "Controles" || p == null) return;
            foreach (Ellipse[] set in gems) foreach (Ellipse gem in set) gem.Fill = p.Held[(int)gem.Tag] > 50 ? gem.Stroke : Brushes.Transparent;
        }

        void Controls()
        {
            gems.Clear();
            const string devices = "Aparelhos ligados";
            StartPads();
            Pad now = Shown;
            if (now == null)
                items.Add(new Item { Id = "esperando", Group = devices, Title = game.Running() ? "O jogo está aberto" : pads.On ? "Procurando os aparelhos…" : "Não consegui ver os aparelhos", Help = pads.On || game.Running() ? "" : "O launcher e o GHClassic.exe precisam ser da mesma versão e estar na mesma pasta." });
            foreach (Pad each in pads.All)
            {
                Pad p = each;
                var item = new Item { Id = "aparelho " + p.Id, Group = devices, Title = PadName(p), Help = p == now ? "Aperte os botões para ver se cada um acende." : "" };
                item.Value = delegate { return (p == Shown ? "● " : "") + (p.Mode == "pad" ? "Toca como controle" : "Toca como guitarra"); };
                item.Changed = delegate { return p.Changed.Contains("1"); };
                item.Panel = delegate(StackPanel at) {
                    if (p != Shown) return;
                    PadPanel(p, at);
                };
                item.Picked = delegate { if (p != Shown) { pad = p.Id; asking = null; pads.Say("cancel"); Later(Relay); } };
                items.Add(item);
            }
            if (pads.All.Count == 1)
                items.Add(new Item { Id = "ligue", Group = devices, Title = "Nenhum controle ligado", Help = "Ligue o controle ou a guitarra no PC. Aparece aqui sozinho, sem precisar fechar o launcher." });
            if (now != null) Buttons(now);
            foreach (Group g in Options.Pages["Controles"]) foreach (Option o in g.Options) Add(o, g.Title);
        }

        void Buttons(Pad now)
        {
            string group = "Botões: " + PadName(now);
            for (int i = 0; i < Actions.GetLength(0); ++i)
            {
                int a = i;
                string action = Actions[a, 0];
                var item = new Item { Id = "botao " + action, Group = group, Title = Actions[a, 1], Help = Actions[a, 3] };
                Ellipse gem = Gem(a, 16); gem.Margin = new Thickness(0, 1, 12, 0); item.Mark = gem; gems.Add(new[] { gem });
                item.Value = delegate { return asking == action ? "Aperte agora…" : ControlName(now.Controls[a]); };
                item.Changed = delegate { return now.Changed[a] == '1'; };
                item.Panel = delegate(StackPanel at) { ButtonPanel(now, a, at); };
                item.Picked = delegate { if (asking != null && asking != action) { asking = null; pads.Say("cancel"); Update(); } };
                items.Add(item);
            }
        }

        void PadPanel(Pad p, StackPanel at)
        {
            var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 16) };
            var set = new Ellipse[5];
            for (int i = 0; i < 5; ++i) { set[i] = Gem(i, 42); set[i].Margin = new Thickness(0, 0, 12, 0); row.Children.Add(set[i]); }
            gems.Add(set); at.Children.Add(row);
            var more = new WrapPanel { Margin = new Thickness(0, 0, 0, 14) };
            for (int i = 5; i < Actions.GetLength(0); ++i)
            {
                Ellipse gem = Gem(i, 14); gem.Margin = new Thickness(0, 2, 7, 0); gems.Add(new[] { gem });
                var one = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 16, 6) };
                one.Children.Add(gem); one.Children.Add(new TextBlock { Text = Actions[i, 1], FontSize = 13, Foreground = Res("Soft") });
                more.Children.Add(one);
            }
            at.Children.Add(more);
            at.Children.Add(Words("Jeito de tocar", 17, null, 4));
            foreach (string mode in new[] { "guitar", "pad" })
            {
                string m = mode;
                var text = new StackPanel { Margin = new Thickness(0, 2, 0, 2) };
                text.Children.Add(new TextBlock { Text = m == "guitar" ? "Como guitarra" : "Como controle" });
                text.Children.Add(new TextBlock { Text = m == "guitar" ? "Segura a cor e palheta" : "Só aperta a cor, sem palhetar", FontSize = 13, Foreground = Res("Soft") });
                var pick = new RadioButton { Content = text, Style = Look("Pick"), GroupName = "modo", Tag = "modo=" + m, IsChecked = p.Mode == m, MinHeight = 52 };
                pick.Checked += delegate { if (p.Mode != m) { pads.Say("mode", p.Id); Say("Salvo. Vale na próxima vez que abrir o jogo.", false); } };
                at.Children.Add(pick);
            }
            Button back = Do("Voltar os botões ao padrão", delegate { pads.Say("reset", p.Id); Say("Este aparelho voltou ao padrão.", false); });
            back.Margin = new Thickness(0, 18, 0, 0); at.Children.Add(back);
            PadsLive();
        }

        void ButtonPanel(Pad p, int a, StackPanel at)
        {
            string action = Actions[a, 0];
            bool waits = asking == action;
            Ellipse gem = Gem(a, 54); gem.HorizontalAlignment = HorizontalAlignment.Left; gem.Margin = new Thickness(0, 0, 0, 12);
            gems.Add(new[] { gem }); at.Children.Add(gem);
            at.Children.Add(Words(waits ? (p.Keyboard ? "Aperte a tecla nova agora…" : "Aperte o botão novo no aparelho agora…") : ControlName(p.Controls[a]), 24, waits ? Res("Hot") : null, 14));
            if (waits)
            {
                at.Children.Add(Words(action == "whammy" && !p.Keyboard ? "Empurre até o fim e solte. Esc desiste." : "Esc desiste.", 14, Res("Soft"), 12));
                at.Children.Add(Do("Desistir", delegate { asking = null; pads.Say("cancel"); Choose(chosen); Update(); }));
            }
            else
            {
                at.Children.Add(Main(p.Keyboard ? "Trocar a tecla" : "Trocar o botão", delegate { asking = action; pads.Binding = true; pads.Say("bind", p.Id, action); Choose(chosen); Update(); }));
                if (p.Controls[a] != "") at.Children.Add(Do("Deixar sem botão", delegate { pads.Say("clear", p.Id, action); Say("Salvo. Vale na próxima vez que abrir o jogo.", false); }));
            }
            PadsLive();
        }

        // As teclas vao para o jogo sem janela, que so as conhece por aqui. A
        // que esta sendo escolhida nao faz mais nada na janela.
        void KeyMessage(ref MSG m, ref bool handled)
        {
            bool down = m.message == 0x100 || m.message == 0x104, up = m.message == 0x101 || m.message == 0x105;
            if ((!down && !up) || page != "Controles" || !pads.On || !Window.IsActive) return;
            long l = m.lParam.ToInt64();
            int code = (int)(l >> 16) & 0xFF;
            // Teclado virtual e afins mandam so a letra.
            if (code == 0) code = (int)MapVirtualKey((uint)m.wParam.ToInt64(), 0);
            int key = Scan(code, ((l >> 24) & 1) != 0);
            if (asking != null) handled = true;
            if (asking != null && down && key == 41) { asking = null; pads.Say("cancel"); Choose(chosen); Update(); return; }
            if (key == 0 || key == 41) return;
            if (down && keysDown.Add(key)) pads.Say("key", key.ToString(), "1");
            if (up && keysDown.Remove(key)) pads.Say("key", key.ToString(), "0");
        }

        [System.Runtime.InteropServices.DllImport("user32.dll")] static extern uint MapVirtualKey(uint code, uint type);

        void LetKeysGo() { foreach (int key in keysDown) pads.Say("key", key.ToString(), "0"); keysDown.Clear(); }

        // O numero que o Windows da a tecla, no que o SDL (o do USB) da. Pela
        // posicao, nao pela letra: serve em qualquer teclado.
        static readonly int[] Plain = {
            0, 41, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 45, 46, 42, 43, 20, 26, 8, 21, 23, 28, 24, 12, 18, 19, 47, 48, 40, 224, 4, 22, 7, 9, 10, 11, 13, 14, 15, 51, 52, 53, 225, 49,
            29, 27, 6, 25, 5, 17, 16, 54, 55, 56, 229, 85, 226, 44, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 83, 71, 95, 96, 97, 86, 92, 93, 94, 87, 89, 90, 91, 98, 99, 0, 0, 100, 68, 69 };
        static readonly Dictionary<int, int> Extended = new Dictionary<int, int> {
            { 0x1C, 88 }, { 0x1D, 228 }, { 0x35, 84 }, { 0x38, 230 }, { 0x45, 83 }, { 0x47, 74 }, { 0x48, 82 }, { 0x49, 75 }, { 0x4B, 80 }, { 0x4D, 79 }, { 0x4F, 77 }, { 0x50, 81 }, { 0x51, 78 }, { 0x52, 73 }, { 0x53, 76 }, { 0x5B, 227 }, { 0x5C, 231 }, { 0x5D, 101 } };
        public static int Scan(int code, bool extended)
        {
            int key;
            if (extended) return Extended.TryGetValue(code, out key) ? key : 0;
            return code == 0x73 ? 135 : code == 0x7E ? 133 : code < Plain.Length ? Plain[code] : 0;
        }
    }
}
