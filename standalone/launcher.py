"""Windows launcher for The Abyss in a player-selected offline PD2 installation."""
from __future__ import annotations

from pathlib import Path
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from standalone import install

_TITLE = "The Abyss"


class Launcher(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title(_TITLE)
        self.minsize(600, 420)
        self.columnconfigure(0, weight=1)
        self.protocol("WM_DELETE_WINDOW", self._close)
        self.folder = tk.StringVar()
        self.status = tk.StringVar(value="Select the PD2 folder; Play installs or updates the mod automatically.")
        self.events = queue.Queue()
        self.busy = False
        assets = Path(__file__).resolve().parent / "assets"
        self.portal_image = tk.PhotoImage(file=str(assets / "red-portal.png")).subsample(3, 3)
        self.iconbitmap(default=str(assets / "red-portal.ico"))

        frame = ttk.Frame(self, padding=18)
        frame.grid(sticky="nsew")
        frame.columnconfigure(0, weight=1)
        heading = ttk.Frame(frame)
        heading.grid(row=0, column=0, columnspan=2, sticky="w", pady=(0, 8))
        ttk.Label(heading, image=self.portal_image).grid(row=0, column=0, padx=(0, 12))
        ttk.Label(heading, text=_TITLE, font=("TkDefaultFont", 18, "bold")).grid(
            row=0, column=1, sticky="w")
        ttk.Label(frame, text="Single Player only • PD2 Season 14 patch 2\n"
                              "The selected folder will be modified. Copy PD2 first to protect your original.\n"
                              "This does not block PD2 Online; using the mod online may risk your account.\n"
                              "In Single Player, click Enter the Abyss or Return to the Abyss.",
                  justify="left", wraplength=560).grid(row=1, column=0, columnspan=2, sticky="w", pady=(0, 12))
        ttk.Label(frame, text="PD2 installation folder to modify").grid(row=2, column=0, columnspan=2, sticky="w")
        self.folder_entry = ttk.Entry(frame, textvariable=self.folder)
        self.folder_entry.grid(row=3, column=0, sticky="ew", pady=(3, 12))
        self.folder_button = ttk.Button(frame, text="Browse…", command=self.browse)
        self.folder_button.grid(row=3, column=1, padx=(8, 0), pady=(3, 12))
        buttons = ttk.Frame(frame)
        buttons.grid(row=4, column=0, columnspan=2, sticky="w")
        self.play_button = ttk.Button(buttons, text="Play", command=self.play)
        self.play_button.grid(row=0, column=0, padx=(0, 8))
        self.controls = (self.folder_entry, self.folder_button, self.play_button)
        if install.is_wine():
            wine_button = ttk.Button(buttons, text="Play in Wine", command=lambda: self.play(wine=True))
            wine_button.grid(row=0, column=1, padx=(0, 8))
            self.controls += (wine_button,)
            self.status.set("Play in Wine maximizes the game after the intro, with sound enabled.")
        ttk.Button(buttons, text="Licenses", command=self.show_licenses).grid(row=0, column=2)
        ttk.Label(frame, textvariable=self.status, wraplength=540, justify="left").grid(
            row=5, column=0, columnspan=2, sticky="ew", pady=(14, 0))
        self._initial_paths()
        self.after(100, self._deliver)

    def _initial_paths(self):
        folder = Path(sys.executable).resolve().parent if getattr(sys, "frozen", False) else Path.cwd()
        if (folder / "ProjectD2/Game.exe").is_file():
            self.folder.set(str(folder))

    def _close(self):
        if self.busy:
            messagebox.showinfo(_TITLE, "Wait for the current action to finish.", parent=self)
        else:
            self.destroy()

    def show_licenses(self):
        directory = Path(__file__).resolve().parent / "licenses"
        try:
            names = ("Python.txt", "PyInstaller.txt", "OpenSSL.txt", "zlib.txt",
                     "StormLib.txt", "StormLib-components.txt", "BH-AGPL.txt", "BH-Apache.txt",
                     "Native-components.txt", "Portal-art.txt", "DS1-Studio.txt", "Signature.txt")
            notices = [(name, (directory / name).read_text(encoding="utf-8")) for name in names]
        except (OSError, UnicodeError, ValueError) as error:
            messagebox.showerror(_TITLE, str(error), parent=self)
            return
        window = tk.Toplevel(self)
        window.title(f"{_TITLE} — licenses")
        window.geometry("780x600")
        window.columnconfigure(0, weight=1)
        window.rowconfigure(0, weight=1)
        text = tk.Text(window, wrap="word")
        scroll = ttk.Scrollbar(window, command=text.yview)
        text.configure(yscrollcommand=scroll.set)
        text.grid(row=0, column=0, sticky="nsew")
        scroll.grid(row=0, column=1, sticky="ns")
        text.insert("end", "The native BH source and its notices are provided with each release.\n\n")
        for name, content in notices:
            text.insert("end", f"--- {name} ---\n\n{content}\n\n")
        text.configure(state="disabled")


    def browse(self):
        path = filedialog.askdirectory(parent=self, mustexist=True)
        if path:
            self.folder.set(path)

    def _path(self):
        folder = self.folder.get().strip()
        if not folder:
            raise ValueError("Choose the PD2 installation folder to modify.")
        return Path(folder)

    def _run(self, message, operation, success):
        if self.busy:
            return
        try:
            folder = self._path()
        except ValueError as error:
            messagebox.showerror(_TITLE, str(error), parent=self)
            return
        self.busy = True
        for control in self.controls:
            control.state(["disabled"])
        self.status.set(message)

        def worker():
            try:
                self.events.put((success, operation(folder), None))
            except Exception as error:
                self.events.put((success, None, error))
        threading.Thread(target=worker, daemon=True).start()

    def _deliver(self):
        try:
            while True:
                success, result, error = self.events.get_nowait()
                self.busy = False
                for control in self.controls:
                    control.state(["!disabled"])
                if error:
                    self.status.set("Action failed. No automatic retry was attempted.")
                    messagebox.showerror(_TITLE, str(error), parent=self)
                else:
                    self.status.set(success(result))
        except queue.Empty:
            pass
        self.after(100, self._deliver)

    def play(self, *, wine=False):
        if wine:
            try:
                configured = install.wine_game_is_win7()
            except OSError as error:
                messagebox.showerror(_TITLE, f"Cannot read Wine settings: {error}", parent=self)
                return
            if not configured and not messagebox.askyesno(
                    _TITLE, "Set Game.exe to Windows 7 mode in this Wine prefix?\n\n"
                    "This replaces the Windows version setting for every Game.exe in this prefix. "
                    "It stays in effect until you change it in winecfg. Other programs are unaffected.\n\n"
                    "The Abyss will maximize after the intro, with sound enabled.", parent=self, default="no"):
                return
        self._run(f"Checking for updates and starting {_TITLE}…",
                  lambda folder: install.play(folder, wine=wine),
                  lambda result: "Choose Single Player. Online play is not blocked and may risk your account."
                  if result[1] else
                  "Update unavailable; started the installed version. Choose Single Player.")


def main():
    Launcher().mainloop()


if __name__ == "__main__":
    main()
