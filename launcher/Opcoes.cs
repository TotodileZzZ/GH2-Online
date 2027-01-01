// As opcoes que o launcher mostra, por aba. Os nomes e valores sao os de
// config/settings.template.ini; o teste confere todos contra o jogo.
using System.Collections.Generic;

namespace GH2Launcher
{
    public enum Kind { Choice, Slider }

    public sealed class Option
    {
        public string Key, Title, Help, Unit = "";
        public Kind Kind;
        public string[] Values, Labels;
        public int Min, Max, Step = 1;
    }

    public sealed class Group
    {
        public string Title;
        public List<Option> Options = new List<Option>();
        public Group(string title, params Option[] options) { Title = title; Options.AddRange(options); }
    }

    public static class Options
    {
        public static Option On(string key, string title, string help, string on = "true", string off = "false") { return Pick(key, title, help, on, "Ligado", off, "Desligado"); }
        public static Option Pick(string key, string title, string help, params string[] pairs)
        {
            var o = new Option { Key = key, Title = title, Help = help, Kind = Kind.Choice, Values = new string[pairs.Length / 2], Labels = new string[pairs.Length / 2] };
            for (int i = 0; i < o.Values.Length; ++i) { o.Values[i] = pairs[2 * i]; o.Labels[i] = pairs[2 * i + 1]; }
            return o;
        }
        static Option Bar(string key, string title, string help, int min, int max, int step, string unit)
        {
            return new Option { Key = key, Title = title, Help = help, Kind = Kind.Slider, Min = min, Max = max, Step = step, Unit = unit };
        }

        public static readonly Dictionary<string, Group[]> Pages = new Dictionary<string, Group[]>
        {
            { "Controles", new[] {
                new Group("GERAL",
                    Pick("online_local_input", "Você joga com", "O que o jogo aceita neste PC. Guitarra conta como controle.", "both", "Todos", "keyboard", "Só teclado", "pad", "Só controle"),
                    On("lefty", "Jogador 1 canhoto", "Vira a pista ao contrário."),
                    On("lefty_p2", "Jogador 2 canhoto", "Vira a pista ao contrário.")) } },
            { "Imagem", new[] {
                new Group("TELA",
                    On("fullscreen", "Tela cheia", "No jogo, F11 também troca."),
                    On("widescreen", "Imagem larga (16:9)", "Desligada, fica quadrada como na TV antiga."),
                    On("vsync", "Sincronizar com o monitor", "Evita cortes na imagem."),
                    Pick("frame_rate_cap", "Limite de quadros", "60 é o do jogo original.", "60", "60", "120", "120", "144", "144", "240", "240", "0", "Sem limite"),
                    Pick("perf_overlay", "Mostrar desempenho", "No canto de cima, à esquerda.", "off", "Não", "fps", "FPS", "graph", "Gráfico", "full", "Tudo")),
                new Group("QUALIDADE",
                    Pick("msaa", "Suavizar serrilhado", "Mais alto pesa mais na placa de vídeo.", "1", "Não", "2", "2x", "4", "4x", "8", "8x", "16", "16x"),
                    Bar("render_scale", "Nitidez da imagem", "Abaixo de 100% deixa o jogo mais leve.", 50, 200, 25, "%"),
                    On("high_detail", "Personagens detalhados de longe", ""),
                    On("depth_of_field", "Fundo desfocado", ""),
                    On("temporal_aa", "Reduzir cintilação", "Só faz diferença com o visual do Xbox 360."),
                    Pick("lighting", "Iluminação", "Só faz diferença com o disco do Xbox 360.", "last_gen", "PS2", "next_gen", "Xbox 360")) } },
            { "Som", new[] {
                new Group("VOLUME",
                    Bar("band_volume", "Banda", "", 0, 11, 1, ""),
                    Bar("guitar_volume", "Guitarra", "", 0, 11, 1, ""),
                    Bar("fx_volume", "Efeitos", "", 0, 11, 1, ""),
                    On("stereo", "Som estéreo", "")),
                new Group("ATRASO",
                    Bar("video_lag_ms", "Atraso da imagem", "Se a TV atrasa a imagem. O jogo mede em Options > Settings.", -200, 300, 5, " ms"),
                    Bar("audio_lag_ms", "Atraso do som", "Se o som chega tarde, como em fone sem fio.", -200, 300, 5, " ms")),
                new Group("QUANDO VOCÊ ERRA",
                    Pick("miss_mute", "O que fica mudo", "", "off", "Nada", "stems", "Só a guitarra", "on", "Guitarra ou tudo"),
                    On("maintain_pitch", "Manter o tom em outra velocidade", "Desligado, a voz fica fina ou grossa.")),
                new Group("MÚSICA DO MENU",
                    Pick("menu_music", "Qual música", "Os outros jogos precisam do disco deles.", "theme", "Tema", "gh1", "GH1", "gh2", "GH2", "gh80s", "Anos 80", "all", "Todas"),
                    Pick("menu_music_order", "Ordem", "", "playlist", "Em ordem", "shuffle", "Misturada", "loop", "Repetir uma")) } },
            { "Partida", new[] {
                new Group("PISTA",
                    Bar("note_speed_easy", "Velocidade no Easy e Medium", "O normal é 43.", 43, 200, 1, ""),
                    Bar("note_speed_hard", "Velocidade no Hard e Expert", "O normal é 60. O 7 do Clone Hero é 70.", 43, 200, 1, ""),
                    Bar("highway_length", "Comprimento da pista", "O normal é 110.", 50, 200, 5, ""),
                    Pick("tap_rope", "Marca das notas de toque", "", "off", "Nenhuma", "line", "Linha", "rails", "Trilhos")),
                new Group("NA TELA",
                    Pick("hud", "Placar", "Completo mostra a sequência e o andamento da música.", "minimal", "Só a pista", "normal", "Normal", "extended", "Completo"),
                    Pick("ladder", "Ranking durante a música", "", "off", "Não", "minimal", "Pequeno", "full", "Completo"),
                    On("ladder_pin_best", "Seu recorde no topo do ranking", ""),
                    On("judgements", "Mostrar se a nota foi cedo ou tarde", ""),
                    On("judgement_ms", "Mostrar o erro em milésimos", "")),
                new Group("JEITO DE TOCAR",
                    On("whammy_hold", "Alavanca vale segurada", "Como do Guitar Hero III em diante."),
                    On("star_power_overlap", "Juntar Star Power com ele ligado", "Como no Clone Hero."),
                    On("strum_limit", "Limite de batidas do PS2", "")),
                new Group("LIBERAR E TREINAR",
                    On("unlock_all", "Liberar tudo no Quickplay", "Músicas, lugares, guitarristas e guitarras. A carreira não muda."),
                    On("song_defaults", "Usar o personagem e o lugar da música", "Desligado, você escolhe."),
                    On("practice_metronome", "Metrônomo no treino", ""),
                    On("practice_note_click", "Clique em cada nota no treino", "")) } },
            { "Avancado", new[] {
                new Group("ABERTURA E CARREGAMENTO",
                    Pick("loading", "Telas de carregamento", "", "fast", "Pular", "authentic", "Como no PS2"),
                    Pick("boot", "Logos e vídeo de abertura", "", "auto", "Automático", "true", "Mostrar", "false", "Pular")),
                new Group("SISTEMA",
                    On("discord_status", "Mostrar a música no Discord", ""),
                    On("export_card", "Salvar também para o PCSX2", ""),
                    Pick("prefer", "Se houver .chd e .iso", "", "chd", "Usar .chd", "iso", "Usar .iso"),
                    On("vector_fonts", "Letras nítidas", ""),
                    On("mipmaps", "Suavizar texturas de longe", "")) } },
        };
    }
}
