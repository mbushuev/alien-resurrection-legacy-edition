// .NET Framework 4.8 bootstrap. No admin rights, shell commands or global installs.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Windows.Forms;

sealed class Setup : Form {
    const string Archive = "w64devkit-x64-2.8.0.7z.exe";
    static readonly bool Russian = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "ru";
    static string T(string ru, string en) { return Russian ? ru : en; }
    static string Here { get { return Path.GetDirectoryName(Application.ExecutablePath); } }

    // Only named switches and filesystem paths. Quote trailing slashes using
    // the Windows argv convention. Quotes are illegal in a Windows path.
    static string Quote(string s) {
        if (s.IndexOf('"') >= 0) throw new ArgumentException("Invalid path");
        return "\"" + s + new string('\\', s.Length - s.TrimEnd('\\').Length) + "\"";
    }

    static int Run(List<string> args, Action<string> write) {
        for (int i = 0; i + 1 < args.Count; ++i) {
            switch (args[i]) {
                case "--target": case "--disc": case "--compiler": case "--media": case "--ffmpeg-zip":
                    ++i;
                    if (String.IsNullOrWhiteSpace(args[i])) throw new ArgumentException("Empty path");
                    args[i] = Path.GetFullPath(args[i]);
                    break;
            }
        }
        string work = Path.Combine(Path.GetTempPath(), "Reborn-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(work);
        try {
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("payload"))
            using (var z = new ZipArchive(stream, ZipArchiveMode.Read)) z.ExtractToDirectory(work);
            string archive = Path.Combine(Here, Archive);
            if (!args.Contains("--compiler") && File.Exists(archive)) {
                args.Add("--compiler"); args.Add(archive);
            }
            string video = Path.Combine(Here, "ffmpeg-9.1-essentials_build.zip");
            if (args.Contains("--smooth-movies") && !args.Contains("--ffmpeg-zip") && File.Exists(video)) {
                args.Add("--ffmpeg-zip"); args.Add(video);
            }
            var p = new ProcessStartInfo(Path.Combine(work, "py", "python.exe"),
                "-I -B -X utf8 -u tools/install.py " + String.Join(" ", args.ConvertAll(Quote))) {
                WorkingDirectory = work, UseShellExecute = false, CreateNoWindow = true,
                StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8,
                RedirectStandardOutput = true, RedirectStandardError = true
            };
            p.EnvironmentVariables["TEMP"] = p.EnvironmentVariables["TMP"] = work;
            using (var proc = Process.Start(p)) {
                var errors = proc.StandardError.ReadToEndAsync();
                string line;
                while ((line = proc.StandardOutput.ReadLine()) != null) write(line);
                proc.WaitForExit();
                if (errors.Result.Length != 0) write(errors.Result);
                return proc.ExitCode;
            }
        } finally {
            Directory.Delete(work, true);
        }
    }

    [STAThread]
    static int Main(string[] argv) {
        var args = new List<string>(argv);
        if (args.Count > 0) {
            string log = null;
            int k = args.IndexOf("--log");
            if (k >= 0 && k+1 < args.Count) { log = args[k+1]; args.RemoveRange(k, 2); }
            try {
                using (var output = log == null ? Console.Out : new StreamWriter(
                       new FileStream(log, FileMode.CreateNew, FileAccess.Write, FileShare.Read))) {
                    Action<string> write = line => { output.WriteLine(line); output.Flush(); };
                    try { return Run(args, write); }
                    catch (Exception ex) { write(ex.Message); return 1; }
                }
            } catch (Exception) { return 2; }
        }
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new Setup());
        return 0;
    }

    TextBox target, disc;
    CheckBox download, smooth;
    Button install, rollback;
    ProgressBar progress;
    Label status;
    bool busy;
    readonly Color mint = Color.FromArgb(120, 236, 189);
    readonly Color panel = Color.FromArgb(24, 43, 42);

    Label Caption(string text, int y, int h) {
        var label = new Label { Text = text, Location = new Point(32, y),
            Size = new Size(636, h), ForeColor = ForeColor, UseMnemonic = false };
        Controls.Add(label); return label;
    }

    Button ActionButton(string text, int x, int y, int width) {
        var btn = new Button { Text = text, Location = new Point(x, y), Size = new Size(width, 36),
            BackColor = panel, FlatStyle = FlatStyle.Flat, Cursor = Cursors.Hand };
        btn.FlatAppearance.BorderColor = Color.FromArgb(59, 105, 95);
        Controls.Add(btn); return btn;
    }

    TextBox Field(string text, int y, bool file) {
        Caption(text, y, 24);
        var box = new TextBox { Location = new Point(32, y+31), Width = 516,
            BackColor = panel, ForeColor = Color.White, BorderStyle = BorderStyle.FixedSingle };
        Controls.Add(box);
        ActionButton(T("Обзор", "Browse"), 560, y+26, 108).Click += delegate {
            if (file) {
                using (var dlg = new OpenFileDialog { Filter = "CUE / Track 1 (*.cue;*.bin)|*.cue;*.bin" })
                    if (dlg.ShowDialog(this) == DialogResult.OK) box.Text = dlg.FileName;
            } else {
                using (var dlg = new FolderBrowserDialog { Description = text, SelectedPath = box.Text })
                    if (dlg.ShowDialog(this) == DialogResult.OK) box.Text = dlg.SelectedPath;
            }
        };
        return box;
    }

    Setup() {
        Text = "Alien Resurrection: Reborn";
        Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        Font = new Font("Segoe UI", 10.5f);
        AutoScaleMode = AutoScaleMode.Dpi;
        AutoScaleDimensions = new SizeF(96, 96);
        ClientSize = new Size(700, 604);
        StartPosition = FormStartPosition.CenterScreen;
        FormBorderStyle = FormBorderStyle.FixedSingle;
        MaximizeBox = false;
        BackColor = Color.FromArgb(10, 21, 21);
        ForeColor = Color.FromArgb(224, 240, 233);
        var title = Caption("R E B O R N", 24, 42);
        title.ForeColor = mint; title.Font = new Font("Segoe UI Semibold", 21f);
        Caption(T("Установка и обновление   /   Windows x64", "Install and update   /   Windows x64"), 71, 27);
        target = Field(T("Папка игры — новая или с прежней версией Reborn", "New folder or existing Reborn installation"), 116, false);
        target.Text = File.Exists(Path.Combine(Here, "AlienResurrectionReborn.exe")) ? Here :
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", "AlienResurrectionReborn");
        disc = Field(T("Свой диск USA · SLUS-00633 — CUE или BIN первой дорожки", "Your USA disc · SLUS-00633 — CUE or Track 1 BIN"), 197, true);
        var included = Caption(T("В КОМПЛЕКТЕ", "INCLUDED"), 282, 24);
        included.ForeColor = mint;
        Caption(T("HD-интерфейс, экраны загрузки и переводы на 6 языков",
                  "HD interface, loading screens and translations in 6 languages"), 309, 32);
        download = new CheckBox { Text = T("Скачать с GitHub недостающие w64devkit (60 МБ) и FFmpeg (120 МБ)",
            "Allow missing downloads from GitHub · w64devkit 60 MB, FFmpeg 120 MB"), Checked = true,
            Location = new Point(32, 334), Size = new Size(636, 28) };
        Controls.Add(download);
        smooth = new CheckBox { Text = T("Сгладить видео с диска без нейросетей (FFmpeg, несколько минут)",
            "Smooth movies from your disc with FFmpeg (adds several minutes)"), Checked = true,
            Location = new Point(32, 365), Size = new Size(636, 28) };
        Controls.Add(smooth);
        progress = new ProgressBar { Location = new Point(32, 405), Size = new Size(636, 7) };
        Controls.Add(progress);
        status = Caption(T("Закройте игру. Сейвы и настройки сохранятся. При обновлении можно оставить поле диска пустым, если он остался на месте.",
            "Close the game. Saves and settings stay in place. Leave the disc blank to reuse the path recorded by a previous setup."), 430, 80);
        rollback = ActionButton(T("Вернуть прошлую версию", "Restore previous version"), 32, 535, 250);
        install = ActionButton(T("Установить или обновить", "Install or update"), 401, 535, 267);
        install.BackColor = mint; install.ForeColor = BackColor;
        install.Click += delegate { Start(false); };
        rollback.Click += delegate { Start(true); };
        FormClosing += (s,e) => { if (busy) e.Cancel = true; };
    }

    static string Localize(string text) {
        if (!Russian) return text;
        if (text.StartsWith("Installed ")) return "Готово   /   " + text.Substring(10);
        if (text.StartsWith("Downloading ")) return "Загрузка компилятора";
        if (text.StartsWith("Extracting ")) return "Распаковка компилятора";
        if (text.StartsWith("Checking USA")) return "Проверка диска USA";
        if (text.StartsWith("Checking HD")) return "Проверка HD-интерфейса и переводов";
        if (text == "Checking FFmpeg") return "Проверка FFmpeg";
        if (text.StartsWith("Movie ")) return "Обработка видео " + text.Substring(6);
        if (text.StartsWith("Checking installation")) return "Проверка установленной версии";
        if (text.StartsWith("Translating ")) return "Перевод программ с диска в исходный код";
        if (text.StartsWith("Reusing ")) return "Повторное использование проверенного кода игры";
        if (text.StartsWith("Linking ")) return "Сборка исполняемого файла Reborn";
        if (text.StartsWith("Backing ")) return "Резервная копия и установка";
        if (text == "Restored") return "Прошлая версия восстановлена";
        return text;
    }

    async void Start(bool undo) {
        if (busy || target.Text.Trim().Length == 0) return;
        if (undo && MessageBox.Show(this, T("Вернуть предыдущую версию Reborn?", "Restore the previous Reborn version?"),
                Text, MessageBoxButtons.YesNo) != DialogResult.Yes) return;
        var args = new List<string> { "--target", target.Text.Trim() };
        if (undo) args.Add("--rollback");
        else {
            if (disc.Text.Trim().Length > 0) { args.Add("--disc"); args.Add(disc.Text.Trim()); }
            if (smooth.Checked) args.Add("--smooth-movies");
            if (download.Checked) args.Add("--download");
        }
        busy = true;
        foreach (Control c in Controls) if (c is Button || c is TextBox || c is CheckBox) c.Enabled = false;
        progress.Value = 0;
        status.Text = T("Подготовка. Первая сборка может занять несколько минут.", "Preparing. First build may take several minutes.");
        string error = "";
        try {
            int code = await System.Threading.Tasks.Task.Run(() => Run(args, line => {
                if (!line.StartsWith("@")) { error += line + Environment.NewLine; return; }
                int i = line.IndexOf(' ');
                int value = Int32.Parse(line.Substring(1, i-1));
                Invoke((Action)delegate { status.Text = Localize(line.Substring(i+1)); progress.Value = value; });
            }));
            if (code != 0) throw new Exception(error);
            if (!undo) status.Text += T("\r\nЗапустите AlienResurrectionReborn.exe из папки игры.",
                                        "\r\nOpen AlienResurrectionReborn.exe in the game folder.");
        } catch (Exception ex) {
            status.Text = T("Операция не завершена. Закройте игру и проверьте пути.", "Operation incomplete. Close the game and check the paths.");
            MessageBox.Show(this, status.Text + "\r\n\r\n" + ex.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
        } finally {
            busy = false;
            foreach (Control c in Controls) c.Enabled = true;
        }
    }
}
