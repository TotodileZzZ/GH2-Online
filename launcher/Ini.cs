// O settings.ini, lido e gravado pelas regras do jogo (src/settings/settings.cpp):
// "chave = valor   # nota", a nota so depois de um espaco. So a linha mudada e
// tocada; o que o launcher nao conhece fica como esta.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace GH2Launcher
{
    public sealed class Ini
    {
        static readonly Encoding Utf8 = new UTF8Encoding(false);
        readonly string file;
        readonly Dictionary<string, string> defaults = new Dictionary<string, string>();
        readonly Dictionary<string, string> sections = new Dictionary<string, string>();
        List<string> lines = new List<string>();
        DateTime seen;

        public Ini(string file, string template)
        {
            this.file = file;
            string section = "";
            foreach (string line in Split(template))
            {
                string name = SectionOf(line), key, value;
                int a, b;
                if (name != null) section = name;
                else if (Parse(line, out key, out value, out a, out b)) { defaults[key] = value; sections[key] = section; }
            }
            Load();
        }

        public string Path { get { return file; } }
        public IEnumerable<string> Known { get { return defaults.Keys; } }
        public string Default(string key) { string v; return defaults.TryGetValue(key, out v) ? v : ""; }

        static List<string> Split(string text)
        {
            var list = new List<string>(text.Replace("\r\n", "\n").Split('\n'));
            if (list.Count > 0 && list[list.Count - 1] == "") list.RemoveAt(list.Count - 1);
            return list;
        }

        static string SectionOf(string line)
        {
            string t = line.Trim();
            int end = t.IndexOf(']');
            return t.StartsWith("[") && end > 0 ? t.Substring(1, end - 1).Trim() : null;
        }

        // from e to: onde fica o valor, com os espacos que o separam da nota.
        static bool Parse(string line, out string key, out string value, out int from, out int to)
        {
            key = value = null; from = to = 0;
            string t = line.TrimStart();
            int eq = line.IndexOf('=');
            if (t == "" || t[0] == '#' || t[0] == ';' || t[0] == '[' || eq < 0) return false;
            int note = line.IndexOf('#', eq);
            while (note > 0 && line[note - 1] != ' ' && line[note - 1] != '\t') note = line.IndexOf('#', note + 1);
            from = eq + 1; to = note < 0 ? line.Length : note;
            key = line.Substring(0, eq).Trim();
            value = line.Substring(from, to - from).Trim();
            return true;
        }

        public void Load()
        {
            lines = File.Exists(file) ? Split(File.ReadAllText(file, Utf8)) : new List<string>();
            if (lines.Count > 0) lines[0] = lines[0].TrimStart('\ufeff');
            seen = Stamp();
        }

        DateTime Stamp() { return File.Exists(file) ? File.GetLastWriteTimeUtc(file) : DateTime.MinValue; }

        // Mudou por fora (o proprio jogo grava as opcoes dele): vale a do disco.
        public bool Refresh()
        {
            if (Stamp() == seen) return false;
            Load();
            return true;
        }

        public string Get(string key)
        {
            string found = null, k, v; int a, b;
            foreach (string line in lines)
                if (Parse(line, out k, out v, out a, out b) && k == key) found = v; // a ultima vale, como no jogo
            return found ?? Default(key);
        }

        public void Set(string key, string value) { Set(new Dictionary<string, string> { { key, value } }); }

        public void Set(IDictionary<string, string> values)
        {
            Refresh();
            foreach (var pair in values) Put(pair.Key, pair.Value);
            Save();
        }

        void Put(string key, string value)
        {
            if (value.IndexOfAny(new[] { '\r', '\n' }) >= 0 || (" " + value).Contains(" #"))
                throw new ArgumentException("O jogo não aceita \" #\" aqui: " + value);
            int place = -1, last = -1; string k, v; int a, b;
            for (int i = 0; i < lines.Count; ++i)
                if (Parse(lines[i], out k, out v, out a, out b) && k == key) place = i;
            if (place >= 0)
            {
                string line = lines[place];
                Parse(line, out k, out v, out a, out b);
                string note = line.Substring(b);
                lines[place] = line.Substring(0, a) + " " + (note == "" ? value : value.PadRight(Math.Max(value.Length + 1, b - a - 1)) + note);
                return;
            }
            string section, at = ""; sections.TryGetValue(key, out section);
            for (int i = 0; i < lines.Count; ++i)
            {
                string name = SectionOf(lines[i]);
                if (name != null) at = name;
                if (at == section && lines[i].Trim() != "") last = i;
            }
            if (last < 0)
            {
                if (lines.Count > 0) lines.Add("");
                lines.Add("[" + (section ?? "outros") + "]");
                last = lines.Count - 1;
            }
            lines.Insert(last + 1, key + " = " + value);
        }

        // Por um arquivo ao lado, trocado de uma vez: uma queda de luz no meio
        // nao deixa o arquivo pela metade.
        void Save()
        {
            string fresh = file + ".novo";
            File.WriteAllText(fresh, string.Join("\r\n", lines.ToArray()) + "\r\n", Utf8);
            if (File.Exists(file)) File.Replace(fresh, file, null);
            else File.Move(fresh, file);
            seen = Stamp();
        }
    }
}
