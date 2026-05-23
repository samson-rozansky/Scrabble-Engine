#!/usr/bin/env python3
"""Tkinter GUI for the C++ Scrabble engine."""

from __future__ import annotations

import argparse
import ctypes
import os
import pathlib
import platform
import subprocess
import sys
import tkinter as tk
from tkinter import filedialog, messagebox, ttk


ROOT = pathlib.Path(__file__).resolve().parents[1]
BOARD_SIZE = 15
PREMIUM_LABELS = {
    0: "",
    1: "DL",
    2: "TL",
    3: "DW",
    4: "TW",
}
PREMIUM_COLORS = {
    0: "#f3ead7",
    1: "#b8d9f4",
    2: "#4b91ce",
    3: "#f7b2b0",
    4: "#d65353",
}


class EngineError(RuntimeError):
    pass


def library_name() -> str:
    system = platform.system()
    if system == "Darwin":
        return "libscrabble_c_api.dylib"
    if system == "Windows":
        return "scrabble_c_api.dll"
    return "libscrabble_c_api.so"


def ensure_library(build_dir: pathlib.Path, auto_build: bool) -> pathlib.Path:
    lib_path = build_dir / library_name()
    if lib_path.exists():
        return lib_path
    if not auto_build:
        raise EngineError(f"Engine library not found: {lib_path}")

    build_dir.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cmake", "-S", str(ROOT), "-B", str(build_dir)], check=True)
    subprocess.run(["cmake", "--build", str(build_dir), "--target", "scrabble_c_api"], check=True)
    if not lib_path.exists():
        raise EngineError(f"Build finished but engine library was not created: {lib_path}")
    return lib_path


def default_lexicon_path() -> pathlib.Path:
    lexicon_dir = ROOT / "data" / "lexicons"
    if lexicon_dir.exists():
        preferred = lexicon_dir / "en.txt"
        if preferred.exists():
            return preferred
        candidates = sorted(path for path in lexicon_dir.iterdir() if path.is_file() and path.suffix.lower() == ".txt")
        if candidates:
            return candidates[0]
    return ROOT / "tests" / "fixtures" / "tiny_lexicon.txt"


class Engine:
    def __init__(self, lib_path: pathlib.Path, lexicon_path: pathlib.Path, seed: int) -> None:
        self._lib = ctypes.CDLL(str(lib_path))
        self._handle = None
        self._configure_signatures()
        error = ctypes.create_string_buffer(1024)
        self._handle = self._lib.scrabble_create_game(str(lexicon_path).encode(), seed, error, len(error))
        if not self._handle:
            raise EngineError(error.value.decode() or "Unable to create game")

    def close(self) -> None:
        if self._handle:
            self._lib.scrabble_destroy_game(self._handle)
            self._handle = None

    def _configure_signatures(self) -> None:
        handle = ctypes.c_void_p
        self._lib.scrabble_create_game.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_create_game.restype = handle
        self._lib.scrabble_destroy_game.argtypes = [handle]
        self._lib.scrabble_destroy_game.restype = None
        self._lib.scrabble_current_player.argtypes = [handle]
        self._lib.scrabble_current_player.restype = ctypes.c_int
        self._lib.scrabble_game_over.argtypes = [handle]
        self._lib.scrabble_game_over.restype = ctypes.c_int
        self._lib.scrabble_bag_remaining.argtypes = [handle]
        self._lib.scrabble_bag_remaining.restype = ctypes.c_int
        self._lib.scrabble_player_score.argtypes = [handle, ctypes.c_int]
        self._lib.scrabble_player_score.restype = ctypes.c_int
        self._lib.scrabble_player_rack.argtypes = [handle, ctypes.c_int, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_player_rack.restype = ctypes.c_int
        self._lib.scrabble_board_letter.argtypes = [handle, ctypes.c_int, ctypes.c_int]
        self._lib.scrabble_board_letter.restype = ctypes.c_int
        self._lib.scrabble_board_blank.argtypes = [handle, ctypes.c_int, ctypes.c_int]
        self._lib.scrabble_board_blank.restype = ctypes.c_int
        self._lib.scrabble_board_premium.argtypes = [handle, ctypes.c_int, ctypes.c_int]
        self._lib.scrabble_board_premium.restype = ctypes.c_int
        self._lib.scrabble_apply_play.argtypes = [
            handle,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_int,
        ]
        self._lib.scrabble_apply_play.restype = ctypes.c_int
        self._lib.scrabble_apply_exchange.argtypes = [handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_apply_exchange.restype = ctypes.c_int
        self._lib.scrabble_apply_pass.argtypes = [handle, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_apply_pass.restype = ctypes.c_int
        self._lib.scrabble_generate_moves.argtypes = [handle, ctypes.c_int, ctypes.c_char_p, ctypes.c_int]
        self._lib.scrabble_generate_moves.restype = ctypes.c_int

    def current_player(self) -> int:
        return self._lib.scrabble_current_player(self._handle)

    def game_over(self) -> bool:
        return bool(self._lib.scrabble_game_over(self._handle))

    def bag_remaining(self) -> int:
        return self._lib.scrabble_bag_remaining(self._handle)

    def score(self, player: int) -> int:
        return self._lib.scrabble_player_score(self._handle, player)

    def rack(self, player: int) -> str:
        out = ctypes.create_string_buffer(64)
        self._lib.scrabble_player_rack(self._handle, player, out, len(out))
        return out.value.decode()

    def board_letter(self, row: int, col: int) -> str:
        value = self._lib.scrabble_board_letter(self._handle, row, col)
        return "" if value == 0 else chr(value)

    def board_blank(self, row: int, col: int) -> bool:
        return bool(self._lib.scrabble_board_blank(self._handle, row, col))

    def board_premium(self, row: int, col: int) -> int:
        return self._lib.scrabble_board_premium(self._handle, row, col)

    def play(self, row: int, col: int, direction: int, word: str) -> tuple[bool, str]:
        out = ctypes.create_string_buffer(2048)
        ok = self._lib.scrabble_apply_play(self._handle, row, col, direction, word.encode(), out, len(out))
        return bool(ok), out.value.decode()

    def exchange(self, tiles: str) -> tuple[bool, str]:
        out = ctypes.create_string_buffer(2048)
        ok = self._lib.scrabble_apply_exchange(self._handle, tiles.encode(), out, len(out))
        return bool(ok), out.value.decode()

    def pass_turn(self) -> tuple[bool, str]:
        out = ctypes.create_string_buffer(2048)
        ok = self._lib.scrabble_apply_pass(self._handle, out, len(out))
        return bool(ok), out.value.decode()

    def moves(self, limit: int = 20) -> list[tuple[str, str, str, str, str]]:
        out = ctypes.create_string_buffer(32768)
        self._lib.scrabble_generate_moves(self._handle, limit, out, len(out))
        rows = []
        for line in out.value.decode().splitlines():
            parts = line.split("|")
            if len(parts) == 5:
                rows.append(tuple(parts))
        return rows


class ScrabbleApp(tk.Tk):
    def __init__(self, engine: Engine, lexicon_path: pathlib.Path, lib_path: pathlib.Path) -> None:
        super().__init__()
        self.engine = engine
        self.lexicon_path = lexicon_path
        self.lib_path = lib_path
        self.selected: tuple[int, int] | None = None
        self.title("Scrabble Engine")
        self.minsize(1000, 720)
        self._build_ui()
        self.refresh()
        self.status.config(text=f"Loaded {self.lexicon_path}", foreground="#244c7a")
        self.protocol("WM_DELETE_WINDOW", self._on_close)

    def _build_ui(self) -> None:
        self.columnconfigure(0, weight=1)
        self.columnconfigure(1, weight=0)
        self.rowconfigure(0, weight=1)

        board_frame = ttk.Frame(self, padding=12)
        board_frame.grid(row=0, column=0, sticky="nsew")
        for i in range(BOARD_SIZE + 1):
            board_frame.columnconfigure(i, weight=1, uniform="board")
            board_frame.rowconfigure(i, weight=1, uniform="board")

        self.cells: list[list[tk.Button]] = []
        ttk.Label(board_frame, text="").grid(row=0, column=0, sticky="nsew")
        for col in range(BOARD_SIZE):
            ttk.Label(board_frame, text=chr(ord("A") + col), anchor="center").grid(row=0, column=col + 1, sticky="nsew")
        for row in range(BOARD_SIZE):
            ttk.Label(board_frame, text=str(row + 1), anchor="center").grid(row=row + 1, column=0, sticky="nsew")
            row_cells = []
            for col in range(BOARD_SIZE):
                button = tk.Button(
                    board_frame,
                    text="",
                    width=4,
                    height=2,
                    relief="ridge",
                    font=("Helvetica", 12, "bold"),
                    command=lambda r=row, c=col: self.select_square(r, c),
                )
                button.grid(row=row + 1, column=col + 1, sticky="nsew", padx=1, pady=1)
                row_cells.append(button)
            self.cells.append(row_cells)

        side = ttk.Frame(self, padding=(0, 12, 12, 12))
        side.grid(row=0, column=1, sticky="nsew")
        side.columnconfigure(0, weight=1)

        self.info = ttk.Label(side, text="", justify="left", font=("Helvetica", 13))
        self.info.grid(row=0, column=0, sticky="ew", pady=(0, 12))

        play_box = ttk.LabelFrame(side, text="Play")
        play_box.grid(row=1, column=0, sticky="ew", pady=(0, 12))
        play_box.columnconfigure(1, weight=1)

        ttk.Label(play_box, text="Square").grid(row=0, column=0, sticky="w", padx=8, pady=6)
        self.square_var = tk.StringVar(value="H8")
        ttk.Entry(play_box, textvariable=self.square_var, width=8).grid(row=0, column=1, sticky="ew", padx=8, pady=6)

        ttk.Label(play_box, text="Direction").grid(row=1, column=0, sticky="w", padx=8, pady=6)
        self.direction_var = tk.StringVar(value="Across")
        ttk.Combobox(
            play_box,
            textvariable=self.direction_var,
            values=["Across", "Down"],
            state="readonly",
            width=10,
        ).grid(row=1, column=1, sticky="ew", padx=8, pady=6)

        ttk.Label(play_box, text="Word").grid(row=2, column=0, sticky="w", padx=8, pady=6)
        self.word_var = tk.StringVar()
        ttk.Entry(play_box, textvariable=self.word_var).grid(row=2, column=1, sticky="ew", padx=8, pady=6)

        ttk.Button(play_box, text="Play", command=self.play_word).grid(row=3, column=0, columnspan=2, sticky="ew", padx=8, pady=8)

        action_box = ttk.LabelFrame(side, text="Turn")
        action_box.grid(row=2, column=0, sticky="ew", pady=(0, 12))
        action_box.columnconfigure(1, weight=1)
        ttk.Label(action_box, text="Tiles").grid(row=0, column=0, sticky="w", padx=8, pady=6)
        self.exchange_var = tk.StringVar()
        ttk.Entry(action_box, textvariable=self.exchange_var).grid(row=0, column=1, sticky="ew", padx=8, pady=6)
        ttk.Button(action_box, text="Exchange", command=self.exchange_tiles).grid(row=1, column=0, sticky="ew", padx=8, pady=8)
        ttk.Button(action_box, text="Pass", command=self.pass_turn).grid(row=1, column=1, sticky="ew", padx=8, pady=8)

        moves_box = ttk.LabelFrame(side, text="Generated Moves")
        moves_box.grid(row=3, column=0, sticky="nsew", pady=(0, 12))
        side.rowconfigure(3, weight=1)
        moves_box.rowconfigure(0, weight=1)
        moves_box.columnconfigure(0, weight=1)
        self.moves_list = tk.Listbox(moves_box, height=12, font=("Menlo", 12))
        self.moves_list.grid(row=0, column=0, sticky="nsew", padx=8, pady=8)
        self.moves_list.bind("<<ListboxSelect>>", self.use_selected_move)
        ttk.Button(moves_box, text="Refresh Moves", command=self.refresh_moves).grid(row=1, column=0, sticky="ew", padx=8, pady=(0, 8))

        self.status = ttk.Label(side, text="", wraplength=320, foreground="#244c7a")
        self.status.grid(row=4, column=0, sticky="ew")

        menu = tk.Menu(self)
        game_menu = tk.Menu(menu, tearoff=False)
        game_menu.add_command(label="New Game", command=self.new_game)
        game_menu.add_command(label="Open Lexicon...", command=self.open_lexicon)
        game_menu.add_separator()
        game_menu.add_command(label="Quit", command=self._on_close)
        menu.add_cascade(label="Game", menu=game_menu)
        self.config(menu=menu)

    def select_square(self, row: int, col: int) -> None:
        self.selected = (row, col)
        self.square_var.set(f"{chr(ord('A') + col)}{row + 1}")
        self.refresh_board()

    def parse_square(self) -> tuple[int, int] | None:
        text = self.square_var.get().strip().upper()
        if len(text) < 2:
            return None
        col = ord(text[0]) - ord("A")
        try:
            row = int(text[1:]) - 1
        except ValueError:
            return None
        if 0 <= row < BOARD_SIZE and 0 <= col < BOARD_SIZE:
            return row, col
        return None

    def play_word(self) -> None:
        square = self.parse_square()
        word = self.word_var.get().strip()
        if square is None or not word:
            messagebox.showerror("Invalid Play", "Enter a square like H8 and a word.")
            return
        direction = 0 if self.direction_var.get() == "Across" else 1
        ok, text = self.engine.play(square[0], square[1], direction, word)
        self.status.config(text=text, foreground="#244c7a" if ok else "#a82929")
        if ok:
            self.word_var.set("")
        self.refresh()

    def exchange_tiles(self) -> None:
        tiles = self.exchange_var.get().strip()
        if not tiles:
            messagebox.showerror("Invalid Exchange", "Enter tiles to exchange.")
            return
        ok, text = self.engine.exchange(tiles)
        self.status.config(text=text, foreground="#244c7a" if ok else "#a82929")
        if ok:
            self.exchange_var.set("")
        self.refresh()

    def pass_turn(self) -> None:
        ok, text = self.engine.pass_turn()
        self.status.config(text=text, foreground="#244c7a" if ok else "#a82929")
        self.refresh()

    def refresh(self) -> None:
        self.refresh_board()
        self.refresh_info()
        self.refresh_moves()
        if self.engine.game_over():
            self.status.config(text="Game over.", foreground="#244c7a")

    def refresh_board(self) -> None:
        for row in range(BOARD_SIZE):
            for col in range(BOARD_SIZE):
                letter = self.engine.board_letter(row, col)
                button = self.cells[row][col]
                if letter:
                    text = letter.lower() if self.engine.board_blank(row, col) else letter
                    button.config(text=text, bg="#fffdf7", fg="#202020", activebackground="#fffdf7")
                else:
                    premium = self.engine.board_premium(row, col)
                    label = PREMIUM_LABELS.get(premium, "")
                    color = PREMIUM_COLORS.get(premium, "#f3ead7")
                    button.config(text=label, bg=color, fg="#202020", activebackground=color)
                if self.selected == (row, col):
                    button.config(relief="solid", highlightbackground="#1d4ed8", highlightthickness=3)
                else:
                    button.config(relief="ridge", highlightthickness=0)

    def refresh_info(self) -> None:
        current = self.engine.current_player()
        text = (
            f"Current: Player {current + 1}\n"
            f"Bag: {self.engine.bag_remaining()} tiles\n\n"
            f"Player 1: {self.engine.score(0)}\n"
            f"Rack: {self.engine.rack(0)}\n\n"
            f"Player 2: {self.engine.score(1)}\n"
            f"Rack: {self.engine.rack(1)}"
        )
        self.info.config(text=text)

    def refresh_moves(self) -> None:
        self.moves_list.delete(0, tk.END)
        for coord, direction, word, score, leave in self.engine.moves(20):
            self.moves_list.insert(tk.END, f"{coord:>3} {direction:<6} {word:<15} {score:>3}  leave {leave}")

    def use_selected_move(self, _event: tk.Event) -> None:
        selection = self.moves_list.curselection()
        if not selection:
            return
        line = self.moves_list.get(selection[0])
        parts = line.split()
        if len(parts) >= 3:
            self.square_var.set(parts[0])
            self.direction_var.set("Across" if parts[1] == "across" else "Down")
            self.word_var.set(parts[2])

    def new_game(self) -> None:
        self.engine.close()
        self.engine = Engine(self.lib_path, self.lexicon_path, seed=1)
        self.selected = None
        self.status.config(text="New game started.", foreground="#244c7a")
        self.refresh()

    def open_lexicon(self) -> None:
        path = filedialog.askopenfilename(title="Choose Lexicon", filetypes=[("Text files", "*.txt"), ("All files", "*")])
        if not path:
            return
        try:
            self.engine.close()
            self.lexicon_path = pathlib.Path(path)
            self.engine = Engine(self.lib_path, self.lexicon_path, seed=1)
            self.status.config(text=f"Loaded {self.lexicon_path.name}", foreground="#244c7a")
            self.refresh()
        except Exception as exc:
            messagebox.showerror("Unable to Load Lexicon", str(exc))

    def _on_close(self) -> None:
        self.engine.close()
        self.destroy()


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Python GUI for the C++ Scrabble engine")
    parser.add_argument("--lexicon", default=None, help="Path to a newline-delimited word list")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--build-dir", default=str(ROOT / "build"))
    parser.add_argument("--no-build", action="store_true", help="Do not auto-build the C++ shared library")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    try:
        lib_path = ensure_library(pathlib.Path(args.build_dir), auto_build=not args.no_build)
        lexicon_path = pathlib.Path(args.lexicon) if args.lexicon else default_lexicon_path()
        engine = Engine(lib_path, lexicon_path, args.seed)
        app = ScrabbleApp(engine, lexicon_path, lib_path)
        app.mainloop()
        return 0
    except subprocess.CalledProcessError as exc:
        messagebox.showerror("Build Failed", f"Command failed: {' '.join(exc.cmd)}")
        return exc.returncode
    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        try:
            messagebox.showerror("Scrabble GUI", str(exc))
        except tk.TclError:
            pass
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
