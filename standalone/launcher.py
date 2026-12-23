"""Windows launcher for The Abyss in a player-selected offline PD2 installation."""
from __future__ import annotations

from pathlib import Path
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from standalone import install, launcher_update, releases, telemetry

_TITLE = "The Abyss"


class Launcher(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title(f"{_TITLE} — Launcher {launcher_update.VERSION}")
        self.resizable(False, False)
        self.protocol("WM_DELETE_WINDOW", self._close)
        self.folder = tk.StringVar()
        self.status = tk.StringVar()
        self.version_check = None
        self.installed = None
        self.latest_mod = None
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
        canvas.create_text(30, 32, anchor="nw", text="The Abyss",
                           font=("Georgia", -48, "bold"), fill=ivory)
        canvas.create_text(32, 116, anchor="nw", text="Use a separate copy of Diablo II.",
                           font=strong, fill=ivory)
        canvas.create_text(32, 141, anchor="nw", font=body, fill=ivory,
                           text="The launcher modifies the selected folder.\n"
                                "PD2 Online is not blocked. Playing online with\n"
                                "the mod installed puts your account at risk.")
        canvas.create_text(32, 225, anchor="nw", text="PD2 installation folder", font=strong, fill=ivory)
        version_label = canvas.create_text(width - 32, 225, anchor="ne", font=strong, fill=gold)
        self.show_version = lambda text: canvas.itemconfigure(version_label, text=text)
        fields = tk.Frame(canvas, bg=base)
        canvas.create_window(32, 253, anchor="nw", width=width - 64, window=fields)
        fields.columnconfigure(0, weight=1)
        self.folder_entry = ttk.Entry(fields, textvariable=self.folder, font=body)
        self.folder_entry.grid(row=0, column=0, sticky="ew")
        self.folder_button = ttk.Button(fields, text="Browse…", command=self.browse)
        self.folder_button.grid(row=0, column=1, padx=(10, 0))
        style.configure("Sharing.TCheckbutton", font=strong, background=base, foreground=gold)
        style.map("Sharing.TCheckbutton", background=[("active", base)],
                  foreground=[("disabled", "#bbb1a9")])
        self.sharing = tk.BooleanVar(value=install.decisions.initialize())
        self.sharing_label = tk.StringVar()
        self._sharing_label()
        sharing_row = tk.Frame(self, bg=base, padx=32)
        sharing_row.pack(fill="x", pady=(0, 18))
        switch = ttk.Checkbutton(sharing_row, variable=self.sharing, textvariable=self.sharing_label,
                                 command=self._toggle_sharing, style="Sharing.TCheckbutton")
        switch.pack(anchor="w")
        tk.Label(sharing_row, text="When sharing is on, the launcher uploads anonymous gameplay "
                 "decisions after the game closes to help balance The Abyss. Reports are private "
                 "and kept for 30 days. Sharing is optional.", font=body, bg=base, fg=ivory,
                 wraplength=width - 64, justify="left").pack(anchor="w", pady=(4, 0))
        buttons = tk.Frame(self, bg=base, padx=32)
        buttons.pack(fill="x", pady=(0, 16))
        self.play_button = ttk.Button(buttons, text="Play", style="Play.TButton", command=self.play)
        self.play_button.pack(side="right")
        self.controls = (self.folder_entry, self.folder_button, switch, self.play_button)
        if install.is_wine():
            wine_button = ttk.Button(buttons, text="Play in Wine", command=lambda: self.play(wine=True))
            wine_button.pack(side="right", padx=(0, 10))
            self.controls += (wine_button,)
            self.status.set("Play in Wine maximizes the game after the intro, with sound enabled.")
        ttk.Button(buttons, text="Licenses", command=self.show_licenses).pack(side="left")
        self.privacy = ttk.Button(buttons, text="Privacy & preview", command=self.show_privacy)
        self.privacy.pack(side="left", padx=(10, 0))
        self.controls += (self.privacy,)
        self.configure(bg=base)
        self.status_label = tk.Label(self, textvariable=self.status, font=body, bg=base, fg="#e6daca",
                                     anchor="w", justify="left", wraplength=width - 64, padx=32)
        if self.status.get():
            self.status_label.pack(fill="x", pady=(0, 16))

        def update_row(text, command):
            row = tk.Frame(self, bg=base, padx=32)
            button = ttk.Button(row, text=text, command=command)
            button.pack(side="right")
            self.controls += (button,)
            label = tk.Label(row, font=strong, bg=base, fg=gold)
            label.pack(side="left")
            return row, label

        self.mod_row, self.mod_label = update_row("Update mod", self._update_mod)
        self.launcher_row, self.launcher_label = update_row("Update launcher", self._update)
        self.folder.trace_add("write", self._refresh_version)
        self._initial_paths()
        if getattr(sys, "frozen", False):
            self._worker(launcher_update.check, self._checked)
        self.after(100, self._deliver)

    def _refresh_version(self, *_):
        if self.version_check is not None:
            self.after_cancel(self.version_check)
            self.version_check = None
        self.show_version("")
        self.installed = None
        self.mod_row.pack_forget()
        selected = self.folder.get().strip()
        if not selected or selected.startswith(("\\\\", "//")):
            return

        def display(version, error):
            if request == self.version_check and not self.busy:
                if error:
                    self.show_version("Mod version unavailable")
                else:
                    self.show_version(f"Installed mod: {version}" if version else "Mod not installed")
                    self.installed = version
                    self._show_mod_update()

        request = self.after(250, self._worker, lambda: install.installed_version(Path(selected)), display)
        self.version_check = request

    def _checked(self, result, error):
        if error:
            self.title(self.title() + " — Update check unavailable")
            return
        self.latest_mod, self.launcher_offer = result
        if self.launcher_offer:
            self.launcher_label.configure(text=f"Launcher {self.launcher_offer.release.version} is available.")
            self.launcher_row.pack(fill="x", pady=(0, 16))
        self._show_mod_update()

    def _show_mod_update(self):
        if self.latest_mod and self.latest_mod.newer_than(self.installed):
            self.mod_label.configure(text=f"Mod {self.latest_mod.version} is available.")
            self.mod_row.pack(fill="x", pady=(0, 16), before=self.launcher_row if self.launcher_offer else None)

    def _update_mod(self):
        folder = self._path()
        release = self.latest_mod
        self._run(f"Updating The Abyss to {release.version}…",
                  lambda: install.install(folder, releases.download(release)),
                  lambda state: self.status.set(f"Mod updated to {state['version']}."))

    def _update(self):
        folder = self.folder.get()
        self._run("Verifying the new launcher before restarting…",
                  lambda: self.launcher_offer.restart(folder), lambda _: self.quit())

    def _initial_paths(self):
        if selected := launcher_update.previous_selection():
            self.folder.set(selected)
            return
        folder = Path(sys.executable).resolve().parent if getattr(sys, "frozen", False) else Path.cwd()
        if (folder / "ProjectD2/Game.exe").is_file():
            self.folder.set(str(folder))

    def _close(self):
        if self.busy:
            messagebox.showinfo(_TITLE, "Wait for the current action to finish.", parent=self)
        else:
            self.destroy()

    def _sharing_label(self):
        self.sharing_label.set("Share gameplay decisions: " + ("On" if self.sharing.get() else "Off"))

    def _toggle_sharing(self):
        try:
            install.decisions.configure(self.sharing.get())
        except (OSError, RuntimeError, ValueError):
            self.sharing.set(False)
            messagebox.showerror("Privacy", "Sharing is off for this session. Could not save the "
                                 "setting or clear all queued data. Close other launchers and "
                                 "check folder permissions before restarting.", parent=self.grab_current() or self)
        self._sharing_label()

    def show_privacy(self):
        store = install.decisions
        window = tk.Toplevel(self)
        window.title("Optional gameplay data")
        base, ivory = "#100f10", "#fff5e3"
        window.configure(bg=base)
        window.transient(self)
        window.grab_set()
        window.columnconfigure(0, weight=1)
        window.rowconfigure(3, weight=1)
        description = (
            "Sharing is on by default for this Windows account. You can play with it off. "
            "Each run or resume starts a new anonymous segment with a random ID. "
            "We record the order of events, mod version, class, floor, area, portal positions, "
            "monsters, modifiers, rewards, rerolls, choices, clears, bosses, deaths, exits, "
            "purchases and Tome picks. No names, saves, paths or chat.\n\n"
            f"After the game closes, the launcher uploads batches to {telemetry.HOST}. "
            "The network provider sees your IP address. Reports are private. Events expire "
            "after 30 days. Unsent events may retry after later games and expire after seven "
            "days when the launcher next checks. Turning sharing off clears the queue, "
            "but cannot recall data already sent.")
        tk.Label(window, text=description, wraplength=590, justify="left", bg=base, fg=ivory,
                 font=("Segoe UI", -14)).grid(
            row=0, column=0, sticky="ew", padx=18, pady=14)
        label = tk.Label(window, bg=base, fg=ivory, font=("Segoe UI", -14, "bold"))
        label.grid(row=2, column=0, sticky="w", padx=18)
        text = tk.Text(window, wrap="word", height=9, width=70, bg="#201e1f", fg=ivory,
                       padx=8, pady=8, highlightthickness=0)
        text.grid(row=3, column=0, sticky="nsew", padx=(18, 0), pady=8)
        scroll = ttk.Scrollbar(window, command=text.yview)
        scroll.grid(row=3, column=1, sticky="ns", padx=(0, 18), pady=8)
        text.configure(yscrollcommand=scroll.set)

        def refresh():
            try:
                heading, body = store.preview(share=self.sharing.get())
                value = body.decode("ascii")
            except (OSError, RuntimeError, ValueError):
                heading, value = "Preview unavailable", "Try again after closing the game."
            label.configure(text=heading)
            text.configure(state="normal")
            text.delete("1.0", "end")
            text.insert("end", value)
            text.configure(state="disabled")

        def toggle():
            self._toggle_sharing()
            refresh()

        ttk.Checkbutton(window, variable=self.sharing, command=toggle,
                        textvariable=self.sharing_label, style="Sharing.TCheckbutton").grid(
                            row=1, column=0, sticky="w", padx=18, pady=(0, 14))
        ttk.Button(window, text="Done", command=window.destroy).grid(
            row=4, column=0, sticky="e", padx=18, pady=(0, 12))
        refresh()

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

    def _worker(self, operation, callback):
        def worker():
            try:
                self.events.put((callback, operation(), None))
            except Exception as error:
                self.events.put((callback, None, error))
        threading.Thread(target=worker, daemon=True).start()

    def _run(self, message, operation, success):
        if self.busy:
            return
        self.busy = True
        for control in self.controls:
            control.state(["disabled"])
        self.status.set(message)
        self.status_label.pack(fill="x", pady=(0, 16))

        def finished(result, error):
            self.busy = False
            self._refresh_version()
            for control in self.controls:
                control.state(["!disabled"])
            if error:
                self.status.set("Action failed. No automatic retry was attempted.")
                messagebox.showerror(_TITLE, str(error), parent=self)
            else:
                success(result)
        self._worker(operation, finished)

    def _deliver(self):
        try:
            while True:
                callback, result, error = self.events.get_nowait()
                callback(result, error)
        except queue.Empty:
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
        try:
            folder = self._path()
        except ValueError as error:
            messagebox.showerror(_TITLE, str(error), parent=self)
            return
        share = self.sharing.get()
        self._run(f"Checking for updates and starting {_TITLE}…",
                  lambda: install.play(folder, wine=wine, share=share),
                  lambda result: self.status.set(
                      "Choose Single Player, then Enter the Abyss or Return to the Abyss."
                      if result[1] else
                      "Update unavailable; started the installed version. Choose Single Player."))


def main():
    Launcher().mainloop()


if __name__ == "__main__":
    main()
