"""Zenity frontend for SteamOS Desktop Mode and Linux desktops."""
import os
from pathlib import Path
import shutil
import subprocess
from types import SimpleNamespace


def wizard(setup):
    ru = (os.environ.get("LC_ALL") or os.environ.get("LC_MESSAGES") or
          os.environ.get("LANG", "")).lower().startswith("ru")
    def t(en, rus):
        return rus if ru and rus else en
    if not shutil.which("zenity"):
        raise RuntimeError("Zenity is unavailable. Use --target DIR --disc FILE in a terminal.")
    ui = ["zenity", "--title=Alien Resurrection · Reborn", "--width=540"]

    def ask(*args):
        p = subprocess.run([*ui, *args], stdout=subprocess.PIPE, text=True)
        # Zenity 3 also returns 1 for an extra button, with its label on stdout.
        if p.returncode == 1 and p.stdout.strip() and any(
                a == "--extra-button=" + p.stdout.rstrip("\n") for a in args):
            return p.stdout.rstrip("\n")
        if p.returncode == 1:
            raise SystemExit(0)
        if p.returncode != 0:
            raise RuntimeError("Zenity could not open the setup dialog")
        return p.stdout.rstrip("\n")

    action = ask("--list", "--radiolist", "--height=330", "--hide-header", "--hide-column=2",
                 "--print-column=2", "--column=", "--column=id", "--column=Action",
                 "--text=" + t("Reborn for Linux and Steam Deck\n\nHD interface · Six languages · Vulkan\n"
                              "Keep your original USA disc image available.",
                              "Reborn для Linux и Steam Deck\n\nHD-интерфейс · Шесть языков · Vulkan\n"
                              "Для игры понадобится ваш оригинальный образ диска USA."),
                 "TRUE", "new", t("Install Reborn", "Установить Reborn"),
                 "FALSE", "update", t("Update an existing installation", "Обновить установленную игру"),
                 "FALSE", "rollback", t("Restore the previous version", "Вернуть предыдущую версию"))
    if action not in ("new", "update", "rollback"):
        return 0
    default = Path.home()/"Games/Alien Resurrection Reborn"
    if action == "new":
        browse = t("Browse…", "Обзор…")
        name = ask("--entry", "--text="+t("Installation folder", "Папка установки"),
                   "--entry-text="+str(default), "--extra-button="+browse)
        if name == browse:
            name = ask("--file-selection", "--directory", "--title="+t("Choose an empty folder", "Выберите пустую папку"))
        if not name:
            return 0
        target = Path(name).expanduser()
    else:
        target = Path(ask("--file-selection", "--directory", "--filename="+str(default)+"/",
                          "--title="+t("Folder containing AlienResurrectionReborn",
                                       "Папка с игрой AlienResurrectionReborn")))
        if not (target/"AlienResurrectionReborn").is_file() and not (target/".reborn/pending.json").is_file():
            ask("--error", "--text="+t("Select the installed game directory.", "Выберите папку установленной игры."))
            return 1
    disc = None
    smooth = False
    if action != "rollback":
        disc = Path(ask("--file-selection", "--title="+t("Original USA disc · SLUS-00633",
                                                       "Оригинальный диск USA · SLUS-00633"),
                        "--file-filter=CUE | *.cue *.CUE"))
        if Path("/usr/bin/ffmpeg").is_file():
            choice = ask("--list", "--radiolist", "--height=260", "--hide-header", "--hide-column=2",
                         "--print-column=2", "--column=", "--column=id", "--column=Movies",
                         "--text=" + t("Local movie processing uses FFmpeg and takes several minutes.",
                                       "Обработка видео с диска через FFmpeg займёт несколько минут."),
                         "TRUE", "smooth", t("Smooth movies at original speed", "Сгладить ролики с исходной частотой кадров"),
                         "FALSE", "keep", t("Keep existing playback", "Оставить текущее воспроизведение"))
            smooth = choice == "smooth"
    confirm = t("Restore previous version?", "Вернуть предыдущую версию?") if action == "rollback" else t(
        "Install or update here?\nThe first build may take several minutes.",
        "Установить или обновить игру в этой папке?\nПервая сборка займёт несколько минут.")
    ask("--question", "--no-markup", "--text="+confirm+"\n\n"+str(target))
    dialog = subprocess.Popen([*ui, "--progress", "--auto-close", "--no-cancel",
                               "--text="+t("Preparing…", "Подготовка…")],
                              stdin=subprocess.PIPE, text=True)

    def report(pct, en, rus=None):
        if dialog.poll() is None:
            try:
                print("# " + t(en, rus), pct, sep="\n", file=dialog.stdin, flush=True)
            except BrokenPipeError:
                pass
    try:
        setup(SimpleNamespace(target=target, disc=disc, rollback=action == "rollback", rebuild=False,
                              smooth_movies=smooth), report)
    except Exception as exc:
        dialog.terminate()
        dialog.wait()
        ask("--error", "--no-markup", "--text="+t("Setup failed", "Ошибка установки")+"\n\n"+str(exc))
        return 1
    dialog.wait()
    ask("--info", "--no-markup", "--text="+t("Done. Run the game directly or add it to Steam.",
                                              "Готово. Запустите игру напрямую или добавьте её в Steam.")+
        "\n\n"+str(target/"AlienResurrectionReborn"))
    return 0
