// A pasta do jogo: o disco, os processos, as musicas e a rede deste PC.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;

namespace GH2Launcher
{
    public sealed class Game
    {
        public readonly string Folder, Exe, Discs;
        public Game(string folder)
        {
            Folder = folder;
            Exe = Path.Combine(folder, "GHClassic.exe");
            Discs = Path.Combine(folder, "PUT_DISC_HERE");
        }

        public string Disc()
        {
            if (!Directory.Exists(Discs)) return null;
            return Directory.GetFiles(Discs).FirstOrDefault(f => new[] { ".iso", ".chd", ".bin" }.Contains(Path.GetExtension(f).ToLowerInvariant()));
        }

        // O nome do programa do disco americano, na lista de arquivos dele. Um
        // .chd e comprimido: nao da para ver, e o jogo confere ao abrir.
        public static bool RightDisc(string file)
        {
            if (Path.GetExtension(file).ToLowerInvariant() == ".chd") return true;
            var head = new byte[8 << 20];
            int size = 0, n;
            using (var s = File.OpenRead(file)) while (size < head.Length && (n = s.Read(head, size, head.Length - size)) > 0) size += n;
            return Encoding.ASCII.GetString(head, 0, size).Contains("SLUS_214.47");
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern bool CreateHardLink(string to, string from, IntPtr none);

        // No mesmo disco nao ocupa espaco nenhum; em outro, uma copia.
        public void PlaceDisc(string file, Action<int> percent)
        {
            Directory.CreateDirectory(Discs);
            string to = Path.Combine(Discs, Path.GetFileName(file));
            if (string.Equals(Path.GetFullPath(file), Path.GetFullPath(to), StringComparison.OrdinalIgnoreCase)) return;
            if (File.Exists(to)) throw new IOException("Já existe um arquivo com esse nome em PUT_DISC_HERE.");
            if (CreateHardLink(to, file, IntPtr.Zero)) return;
            string part = to + ".copiando";
            try
            {
                using (var a = File.OpenRead(file)) using (var b = File.Create(part))
                {
                    var buffer = new byte[4 << 20]; int n; long done = 0;
                    while ((n = a.Read(buffer, 0, buffer.Length)) > 0) { b.Write(buffer, 0, n); done += n; percent((int)(100 * done / Math.Max(1, a.Length))); }
                }
                File.Move(part, to);
            }
            finally { if (File.Exists(part)) File.Delete(part); }
        }

        // O leitor de controles do launcher (Controles.cs) e o mesmo programa,
        // e nao conta como jogo aberto.
        public int Reader;
        public bool Running()
        {
            foreach (var p in Process.GetProcessesByName("GHClassic"))
                using (p)
                {
                    try { if (p.Id != Reader && string.Equals(p.MainModule.FileName, Exe, StringComparison.OrdinalIgnoreCase)) return true; }
                    catch (Exception) { }
                }
            return false;
        }

        public void Start(string arguments)
        {
            Process.Start(new ProcessStartInfo(Exe, arguments) { WorkingDirectory = Folder, UseShellExecute = false });
        }

        // Dois jogos neste PC: as opcoes de sempre, cada um com a sua porta, o
        // seu nick e o seu controle.
        public void PrepareTwo(Ini ini, string template)
        {
            for (int n = 1; n <= 2; ++n)
            {
                string folder = Path.Combine(Folder, "teste 2 janelas", n.ToString());
                Directory.CreateDirectory(folder);
                string file = Path.Combine(folder, "settings.ini");
                if (File.Exists(ini.Path)) File.Copy(ini.Path, file, true);
                new Ini(file, template).Set(new Dictionary<string, string> {
                    { "online_mode", "on" }, { "online_peer_ip", "127.0.0.1" }, { "online_port", n == 1 ? "7777" : "7778" },
                    { "online_peer_port", n == 1 ? "7778" : "7777" }, { "online_local_input", n == 1 ? "keyboard" : "pad" },
                    { "player_name", "JANELA " + n }, { "fullscreen", "false" } });
            }
        }

        public void StartTwo(int n) { Start("--data \"" + Path.Combine(Folder, "teste 2 janelas", n.ToString()) + "\""); }

        // Quantas musicas ha numa pasta: cada uma e uma pasta com notes.mid ou
        // notes.chart, ou um arquivo .sng.
        public static int CountSongs(string folder)
        {
            int songs = 0;
            var left = new Stack<string>(); left.Push(folder);
            while (left.Count > 0)
            {
                string at = left.Pop();
                try
                {
                    bool chart = false;
                    foreach (string f in Directory.GetFiles(at))
                    {
                        string name = Path.GetFileName(f).ToLowerInvariant();
                        chart |= name == "notes.mid" || name == "notes.chart";
                        if (name.EndsWith(".sng")) ++songs;
                    }
                    if (chart) ++songs;
                    foreach (string d in Directory.GetDirectories(at)) left.Push(d);
                }
                catch (Exception) { }
            }
            return songs;
        }

        // Os enderecos deste PC, o do ZeroTier primeiro: e o que se passa ao amigo.
        public static List<KeyValuePair<string, string>> Addresses()
        {
            var list = new List<KeyValuePair<string, string>>();
            foreach (var card in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (card.OperationalStatus != OperationalStatus.Up || card.NetworkInterfaceType == NetworkInterfaceType.Loopback) continue;
                bool zero = (card.Description + card.Name).IndexOf("ZeroTier", StringComparison.OrdinalIgnoreCase) >= 0;
                var all = card.GetIPProperties();
                if (!zero && !all.GatewayAddresses.Any(g => g.Address.AddressFamily == AddressFamily.InterNetwork && !g.Address.Equals(IPAddress.Any))) continue;
                foreach (var ip in all.UnicastAddresses)
                    if (ip.Address.AddressFamily == AddressFamily.InterNetwork)
                        list.Insert(zero ? 0 : list.Count, new KeyValuePair<string, string>(zero ? "ZeroTier" : "Rede de casa", ip.Address.ToString()));
            }
            return list;
        }

        // O primeiro dos enderecos do ranking que responde, ou null.
        public static string Board(string urls)
        {
            foreach (string url in urls.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries))
                try
                {
                    var ask = (HttpWebRequest)WebRequest.Create(url.TrimEnd('/') + "/v1/hello");
                    ask.Timeout = 4000; ask.Proxy = null;
                    using (var answer = ask.GetResponse()) using (var text = new StreamReader(answer.GetResponseStream()))
                        if (text.ReadToEnd().Contains("gh2-online")) return url;
                }
                catch (Exception) { }
            return null;
        }
    }
}
