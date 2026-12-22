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
        self.resizable(False, False)
        self.protocol("WM_DELETE_WINDOW", self._close)
        self.folder = tk.StringVar()
        self.status = tk.StringVar(value="Play installs or updates The Abyss in the selected folder.")
        self.events = queue.Queue()
        self.busy = False
        assets = Path(__file__).resolve().parent / "assets"
        self.background = tk.PhotoImage(file=str(assets / "launcher-background.png"))
        self.iconbitmap(default=str(assets / "red-portal.ico"))

        base, ivory, gold = "#100f10", "#fff5e3", "#efbf82"
        body = ("Segoe UI", -15)
        strong = ("Segoe UI", -15, "bold")
        style = ttk.Style(self)
        style.theme_use("clam")
        style.configure("TButton", font=strong, padding=(14, 6), foreground=ivory,
                        background="#302a27", bordercolor="#796453",
                        lightcolor="#302a27", darkcolor="#302a27")
        style.map("TButton", background=[("disabled", "#302a27"), ("pressed", "#211c1a"),
                                         ("active", "#493b30")],
                  foreground=[("disabled", "#bbb1a9")], bordercolor=[("focus", gold)])
        style.configure("Play.TButton", background=gold, foreground=base,
                        lightcolor=gold, darkcolor=gold, bordercolor=gold)
        style.map("Play.TButton", background=[("disabled", "#433932"), ("pressed", "#d59e64"),
                                              ("active", "#ffdaa3")],
                  bordercolor=[("focus", ivory)])
        style.configure("TEntry", padding=7, fieldbackground="#201e1f", foreground=ivory,
                        insertcolor=ivory, bordercolor="#887766", lightcolor="#201e1f",
                        darkcolor="#201e1f")
        style.map("TEntry", bordercolor=[("focus", gold)], fieldbackground=[("disabled", "#201e1f")],
                  foreground=[("disabled", "#c2b9ae")])

        width = self.background.width()
        canvas = tk.Canvas(self, width=width, height=310, background=base, highlightthickness=0)
        canvas.pack()
        canvas.create_image(0, 0, image=self.background, anchor="nw")
        canvas.create_text(32, 24, anchor="nw", text="SINGLE PLAYER ONLY   /   PD2 SEASON 14 PATCH 2",
                           font=("Segoe UI", -12, "bold"), fill=gold)
        canvas.create_text(30, 44, anchor="nw", text="The Abyss",
                           font=("Georgia", -48, "bold"), fill=ivory)
        canvas.create_text(32, 116, anchor="nw", text="Use a separate copy of Diablo II.",
                           font=strong, fill=ivory)
        canvas.create_text(32, 141, anchor="nw", font=body, fill=ivory,
                           text="The launcher modifies the selected folder.\n"
                                "PD2 Online is not blocked. Playing online with\n"
                                "the mod installed puts your account at risk.")
        canvas.create_text(32, 225, anchor="nw", text="PD2 installation folder", font=strong, fill=ivory)
        fields = tk.Frame(canvas, bg=base)
        canvas.create_window(32, 253, anchor="nw", width=width - 64, window=fields)
        fields.columnconfigure(0, weight=1)
        self.folder_entry = ttk.Entry(fields, textvariable=self.folder, font=body)
        self.folder_entry.grid(row=0, column=0, sticky="ew")
        self.folder_button = ttk.Button(fields, text="Browse…", command=self.browse)
        self.folder_button.grid(row=0, column=1, padx=(10, 0))
        buttons = tk.Frame(self, bg=base, padx=32)
        buttons.pack(fill="x")
        self.play_button = ttk.Button(buttons, text="Play", style="Play.TButton", command=self.play)
        self.play_button.pack(side="right")
        self.controls = (self.folder_entry, self.folder_button, self.play_button)
        if install.is_wine():
            wine_button = ttk.Button(buttons, text="Play in Wine", command=lambda: self.play(wine=True))
            wine_button.pack(side="right", padx=(0, 10))
            self.controls += (wine_button,)
            self.status.set("Play in Wine maximizes the game after the intro, with sound enabled.")
        ttk.Button(buttons, text="Licenses", command=self.show_licenses).pack(side="left")
        tk.Label(self, textvariable=self.status, font=body, bg=base, fg="#e6daca",
                 anchor="w", justify="left", wraplength=width - 64, padx=32, pady=18).pack(fill="x")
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
                  lambda result: "Choose Single Player, then Enter the Abyss or Return to the Abyss."
                  if result[1] else
                  "Update unavailable; started the installed version. Choose Single Player.")


def main():
    Launcher().mainloop()


if __name__ == "__main__":
    main()
