"""agb015 companion: a tkinter window on the board's UART.

    python -m companion [--debug]
"""
import faulthandler
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, scrolledtext, ttk

import serial
from serial.tools import list_ports

from .editor import PokemonEditor, SearchBox
from .gifts import (LIBRARY, MAX_ITEM_QUANTITY, MAX_MONEY, gift_items, make_item_gift, make_money_gift, make_pokemon_gift,
                    one_only, upload_lines)
from .pokemon import Pokemon, is_species, pk3_from_game
from .trade import (RECEIVED_FOLDER, offer_lines, offer_notes, received_pokemon, save_received, trainer_problems,
                    wanted_types)

LED_COLOURS = {"unarmed": "#d9342b", "armed": "#2e9e44", "delivering": "#2f63d6", "delivered": "#2f63d6"}
LED_OFF = "#9a9a9a"
NOTE_COLOUR = "#b8640a"
MESSAGE_COLOUR = "#1f5fbf"
CUSTOM_GIFT = "Custom Pokémon gift"
MONEY_GIFT = "Money gift"
ITEM_GIFT = "Item gift"
RARE_CANDY = 68

TRADE_STEPS = {"players": "a GBA picked the offer: exchanging players", "cards": "exchanging trainer cards",
               "request": "waiting for the GBA to ask for the trade", "answer": "answering the GBA",
               "pokemon": "exchanging the Pokémon", "mail": "exchanging mail", "animation": "the trade animation runs on the GBA",
               "confirm": "confirming the trade", "saving": "the GBA is saving", "done": "trade complete"}

UPLOAD_REPLIES = {("gift", "OK armed"): "Loaded and armed: the board is on the air with it.",
                  ("gift", "OK next"): "Loaded as the next gift: a GBA is being served, it takes over after that session.",
                  ("offer", "OK armed"): "On the Trading Board: FireRed players in the Union Room can pick it now.",
                  ("offer", "OK next"): "Loaded as the next offer: a GBA is being served, it goes on the board after that session."}


class BoardLink(threading.Thread):
    """Owns the serial port, on its own thread so the window never waits on it."""

    def __init__(self, port, lines):
        super().__init__(daemon=True)
        self.port = port
        self.lines = lines
        self.outgoing = queue.Queue()
        self.running = True

    def run(self):
        try:
            board = serial.Serial(self.port, 115200, timeout=0.05, write_timeout=1)
        except (serial.SerialException, OSError) as error:
            self.lines.put("(could not open %s: %s)" % (self.port, error))
            return
        self.lines.put("(connected to %s)" % self.port)
        received = b""
        while self.running:
            try:
                while not self.outgoing.empty():
                    board.write(self.outgoing.get_nowait())
                received += board.read(board.in_waiting or 1)
            except (serial.SerialException, OSError):
                self.lines.put("(the link to the board was lost)")
                break
            while b"\n" in received:
                line, received = received.split(b"\n", 1)
                self.lines.put(line.decode(errors="replace").rstrip("\r"))
        board.close()

    def send(self, line):
        self.outgoing.put((line + "\n").encode())

    def close(self):
        self.running = False
        self.join(timeout=1)


def parse_status(line):
    fields = {}
    for word in line.split()[1:]:
        key, _, value = word.partition("=")
        fields[key] = value
    return fields


GAME_NAMES = {"firered": "FireRed", "leafgreen": "LeafGreen", "ruby": "Ruby", "sapphire": "Sapphire", "emerald": "Emerald"}


def game_description(status):
    game = status.get("game", "none")
    if game == "none":
        return "Game: not connected"
    text = "Game: " + GAME_NAMES.get(game, game)
    if status.get("lang") not in (None, "none", "unknown"):
        text += " (" + status["lang"].capitalize() + ")"
    if status.get("player", "-") != "-":
        text += ", player " + status["player"].replace("_", " ")
    return text


def station_description(status):
    """The text next to the LED."""
    phase = status.get("station", "")
    gift, offer = status.get("gift", "-"), status.get("offer", "-")
    if phase == "unarmed":
        text = "Unarmed: load an event or an offer"
    elif phase == "armed":
        held = [gift] if gift != "-" else []
        held += [offer + " on the Trading Board"] if offer != "-" else []
        text = "Armed: " + " and ".join(held)
    elif status.get("session") == "trade":
        text = ("Trading %s with a GBA" if phase == "delivering" else "%s traded") % offer
    else:
        text = ("Delivering %s to a GBA" if phase == "delivering" else "%s delivered") % gift
    waiting = [name for name in (status.get("next", "-"), status.get("offer_next", "-")) if name != "-"]
    if waiting:
        text += "   (next: " + ", ".join(waiting) + ")"
    return text


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("agb015 companion")
        self.geometry("1120x780")
        self.minsize(980, 640)
        self.lines = queue.Queue()
        self.link = None
        self.upload = []                      # G or P lines still to send
        self.uploading = False
        self.upload_kind = "gift"             # "gift" or "offer"
        self.received = []                    # (raw bytes, Pokemon)
        self.build_top_bar()
        self.tabs = ttk.Notebook(self)
        self.tabs.pack(fill="both", expand=True, padx=8, pady=(0, 8))
        self.build_log_tab()
        self.build_events_tab()
        self.build_trade_tab()
        self.show_status(None)
        self.protocol("WM_DELETE_WINDOW", self.quit_app)
        self.after(50, self.drain_lines)

    def build_top_bar(self):
        bar = ttk.Frame(self, padding=8)
        bar.pack(fill="x")
        ttk.Label(bar, text="Port").pack(side="left")
        self.port = ttk.Combobox(bar, width=28, values=self.port_names())
        self.port.pack(side="left", padx=(4, 4))
        if self.port["values"]:
            self.port.current(0)
        ttk.Button(bar, text="Refresh", command=lambda: self.port.configure(values=self.port_names())).pack(side="left")
        self.connect_button = ttk.Button(bar, text="Connect", command=self.toggle_connection)
        self.connect_button.pack(side="left", padx=(8, 16))

        self.led = tk.Canvas(bar, width=22, height=22, highlightthickness=0)
        self.led_dot = self.led.create_oval(2, 2, 20, 20, fill=LED_OFF, outline="")
        self.led.pack(side="left")
        self.status_text = ttk.Label(bar, text="")
        self.status_text.pack(side="left", padx=(6, 0))
        self.game_text = ttk.Label(bar, text="")
        self.game_text.pack(side="right")

    def port_names(self):
        return [p.device for p in list_ports.comports()]

    def toggle_connection(self):
        if self.link:
            self.link.close()
            self.link = None
            self.upload = []
            self.uploading = False
            self.connect_button.configure(text="Connect")
            self.show_status(None)
            return
        self.link = BoardLink(self.port.get(), self.lines)
        self.link.start()
        self.connect_button.configure(text="Disconnect")
        self.link.send("S")

    def show_status(self, status):
        """status is None when not connected."""
        if not status:
            self.led.itemconfigure(self.led_dot, fill=LED_OFF)
            self.status_text.configure(text="not connected")
            self.game_text.configure(text="Game: board not connected")
            self.board_text.configure(text="Board not connected")
            self.trade_text.configure(text="")
            self.send_button.state(["disabled"])
            self.offer_button.state(["disabled"])
            return
        self.led.itemconfigure(self.led_dot, fill=LED_COLOURS.get(status.get("station", ""), LED_OFF))
        self.status_text.configure(text=station_description(status))
        self.keep.set(status.get("keep") == "1")
        self.offer_keep.set(status.get("offer_keep") == "1")
        self.game_text.configure(text=game_description(status))
        offer = status.get("offer", "-")
        board = "On the board: " + offer if offer != "-" else "Nothing on the board"
        if status.get("offer_next", "-") != "-":
            board += "   (next: " + status["offer_next"] + ")"
        self.board_text.configure(text=board)
        step = status.get("trade", "-")
        self.trade_text.configure(text="Trade: " + TRADE_STEPS.get(step, step) if step != "-" else "")
        self.show_event()
        self.offer_edited()

    def build_log_tab(self):
        tab = ttk.Frame(self.tabs, padding=6)
        self.tabs.add(tab, text="Log")
        self.log = scrolledtext.ScrolledText(tab, wrap="word", font=("Consolas", 10), state="disabled")
        self.log.pack(fill="both", expand=True)
        for tag, colour in (("warn", "#b8640a"), ("error", "#c0241a"), ("state", "#1f5fbf"), ("reply", "#6a6a6a")):
            self.log.tag_configure(tag, foreground=colour)
        controls = ttk.Frame(tab)
        controls.pack(fill="x", pady=(6, 0))
        self.autoscroll = tk.BooleanVar(value=True)
        ttk.Checkbutton(controls, text="Follow", variable=self.autoscroll).pack(side="left")
        ttk.Button(controls, text="Clear", command=self.clear_log).pack(side="left", padx=(12, 0))
        ttk.Button(controls, text="Save…", command=self.save_log).pack(side="left", padx=(6, 0))
        ttk.Label(controls, text="Send a line:").pack(side="left", padx=(18, 4))
        self.command_entry = ttk.Entry(controls, width=30)
        self.command_entry.pack(side="left")
        self.command_entry.bind("<Return>", self.send_typed_line)

    def log_line(self, line):
        tag = ""
        if line.startswith(("OK", "ERR", "S ", "M ")): tag = "reply"
        elif "[warn]" in line: tag = "warn"
        elif "[error]" in line: tag = "error"
        elif "[state]" in line: tag = "state"
        self.log.configure(state="normal")
        self.log.insert("end", line + "\n", tag)
        self.log.configure(state="disabled")
        if self.autoscroll.get():
            self.log.see("end")

    def clear_log(self):
        self.log.configure(state="normal")
        self.log.delete("1.0", "end")
        self.log.configure(state="disabled")
        if self.link:
            self.link.send("R")                 # the board's log too

    def save_log(self):
        path = filedialog.asksaveasfilename(defaultextension=".txt", filetypes=[("Text", "*.txt")])
        if path:
            with open(path, "w") as f:
                f.write(self.log.get("1.0", "end"))

    def send_typed_line(self, event):
        if self.link and self.command_entry.get().strip():
            self.link.send(self.command_entry.get().strip())
            self.command_entry.delete(0, "end")

    def build_events_tab(self):
        tab = ttk.Frame(self.tabs, padding=6)
        self.tabs.add(tab, text="Events")
        left = ttk.Frame(tab)
        left.pack(side="left", fill="y")
        ttk.Label(left, text="Library").pack(anchor="w")
        self.event_list = tk.Listbox(left, width=24, height=14, exportselection=False)
        self.event_list.pack(fill="y", expand=True)
        for key, gift in LIBRARY.items():
            self.event_list.insert("end", gift.name)
        self.event_list.insert("end", CUSTOM_GIFT)
        self.event_list.insert("end", MONEY_GIFT)
        self.event_list.insert("end", ITEM_GIFT)
        self.event_list.bind("<<ListboxSelect>>", lambda e: self.show_event())

        right = ttk.Frame(tab, padding=(12, 0, 0, 0))
        right.pack(side="left", fill="both", expand=True)
        self.event_what = ttk.Label(right, text="", wraplength=640)
        self.event_what.pack(anchor="w")
        self.gift_maker = ttk.Frame(right)
        self.gift_editor = PokemonEditor(self.gift_maker, full=False, on_change=self.show_event)
        self.gift_editor.pack(anchor="w", pady=(6, 0))
        title_row = ttk.Frame(self.gift_maker)
        title_row.pack(anchor="w", pady=(6, 0))
        ttk.Label(title_row, text="Card title (empty: the species)").pack(side="left")
        self.card_title = tk.StringVar()
        self.card_title.trace_add("write", lambda *_: self.show_event())
        ttk.Entry(title_row, width=28, textvariable=self.card_title).pack(side="left", padx=(6, 0))
        self.money_maker = ttk.Frame(right)
        ttk.Label(self.money_maker, text="Amount").pack(side="left")
        self.money_amount = tk.StringVar(value="5000")
        self.money_amount.trace_add("write", lambda *_: self.show_event())
        ttk.Spinbox(self.money_maker, from_=1, to=MAX_MONEY, width=8, textvariable=self.money_amount).pack(side="left", padx=(6, 0))
        ttk.Label(self.money_maker, text="Card title (empty: MONEY GIFT)").pack(side="left", padx=(12, 0))
        self.money_title = tk.StringVar()
        self.money_title.trace_add("write", lambda *_: self.show_event())
        ttk.Entry(self.money_maker, width=28, textvariable=self.money_title).pack(side="left", padx=(6, 0))
        self.item_maker = ttk.Frame(right)
        ttk.Label(self.item_maker, text="Item").pack(side="left")
        self.item_box = SearchBox(self.item_maker, gift_items(), self.item_picked, width=16)
        self.item_box.show(RARE_CANDY)
        self.item_box.pack(side="left", padx=(6, 0))
        ttk.Label(self.item_maker, text="Quantity").pack(side="left", padx=(12, 0))
        self.item_quantity = tk.StringVar(value="1")
        self.item_quantity.trace_add("write", lambda *_: self.show_event())
        self.item_quantity_box = ttk.Spinbox(self.item_maker, from_=1, to=MAX_ITEM_QUANTITY, width=4, textvariable=self.item_quantity)
        self.item_quantity_box.pack(side="left", padx=(6, 0))
        ttk.Label(self.item_maker, text="Card title (empty: ITEM GIFT)").pack(side="left", padx=(12, 0))
        self.item_title = tk.StringVar()
        self.item_title.trace_add("write", lambda *_: self.show_event())
        ttk.Entry(self.item_maker, width=28, textvariable=self.item_title).pack(side="left", padx=(6, 0))

        self.card_heading = ttk.Label(right, text="The card as FireRed shows it:")
        self.card_heading.pack(anchor="w", pady=(8, 2))
        self.card_preview = tk.Text(right, width=42, height=8, font=("Consolas", 11), state="disabled", bg="#f3efe4")
        self.card_preview.pack(anchor="w")
        self.event_sizes = ttk.Label(right, text="")
        self.event_sizes.pack(anchor="w", pady=(4, 10))

        buttons = ttk.Frame(right)
        buttons.pack(anchor="w")
        self.send_button = ttk.Button(buttons, text="Send to the board", command=self.send_event)
        self.send_button.pack(side="left")
        ttk.Button(buttons, text="Disarm", command=lambda: self.send_and_refresh("G drop")).pack(side="left", padx=(8, 0))
        self.keep = tk.BooleanVar(value=False)
        ttk.Checkbutton(right, text="Stay armed after a delivery (otherwise one card per send)", variable=self.keep,
                        command=lambda: self.send_and_refresh("G keep %d" % self.keep.get())).pack(anchor="w", pady=(10, 0))
        self.event_message = ttk.Label(right, text="", foreground=MESSAGE_COLOUR, wraplength=640)
        self.event_message.pack(anchor="w", pady=(10, 0))
        self.event_list.selection_set(0)
        self.show_event()

    def selected_gift(self):
        """Raises ValueError if the gift can't be built."""
        index = self.event_list.curselection()
        if not index:
            return None
        if index[0] < len(LIBRARY):
            return list(LIBRARY.values())[index[0]]
        if index[0] == len(LIBRARY):
            return make_pokemon_gift(self.gift_editor.pokemon(), self.card_title.get().strip())
        if index[0] == len(LIBRARY) + 1:
            try:
                amount = int(self.money_amount.get())
            except ValueError:
                raise ValueError("the amount must be a whole number")
            return make_money_gift(amount, self.money_title.get().strip())
        try:
            quantity = int(self.item_quantity.get())
        except ValueError:
            raise ValueError("the quantity must be a whole number")
        return make_item_gift(self.item_box.value(), quantity, self.item_title.get().strip())

    def item_picked(self):
        """Key items and HMs only come one at a time."""
        if one_only(self.item_box.value()):
            self.item_quantity.set("1")
            self.item_quantity_box.state(["disabled"])
        else:
            self.item_quantity_box.state(["!disabled"])
        self.show_event()

    def show_event(self):
        if not hasattr(self, "event_sizes"):                    # called while the tab is still being built
            return
        custom = self.event_list.curselection() == (len(LIBRARY),)
        money = self.event_list.curselection() == (len(LIBRARY) + 1,)
        item = self.event_list.curselection() == (len(LIBRARY) + 2,)
        if custom and not self.gift_maker.winfo_ismapped():
            self.gift_maker.pack(anchor="w", after=self.event_what)
        elif not custom:
            self.gift_maker.pack_forget()
        if money and not self.money_maker.winfo_ismapped():
            self.money_maker.pack(anchor="w", after=self.event_what, pady=(6, 0))
        elif not money:
            self.money_maker.pack_forget()
        if item and not self.item_maker.winfo_ismapped():
            self.item_maker.pack(anchor="w", after=self.event_what, pady=(6, 0))
        elif not item:
            self.item_maker.pack_forget()
        try:
            gift = self.selected_gift()
        except ValueError as problem:
            self.event_what.configure(text="This gift can't be built yet: " + str(problem))
            self.event_sizes.configure(text="")
            self.send_button.state(["disabled"])
            return
        if not gift:
            return
        self.event_what.configure(text=gift.what)
        self.card_preview.configure(state="normal")
        self.card_preview.delete("1.0", "end")
        self.card_preview.insert("end", "\n".join(gift.lines))
        self.card_preview.configure(state="disabled")
        self.event_sizes.configure(text="card %d bytes, RAM script %d bytes, sent as %d lines" % (len(gift.card), len(gift.ram_script), len(upload_lines(gift))))
        self.send_button.state(["!disabled"] if self.link else ["disabled"])

    def send_and_refresh(self, line):
        if self.link:
            self.link.send(line)
            self.link.send("S")

    def send_event(self):
        try:
            gift = self.selected_gift()
        except ValueError:
            return
        if gift:
            self.start_upload(upload_lines(gift), "gift", gift.name)

    def build_trade_tab(self):
        tab = ttk.Frame(self.tabs, padding=6)
        self.tabs.add(tab, text="Trade")
        self.offer_editor = PokemonEditor(tab, full=True, on_change=self.offer_edited)
        self.offer_editor.pack(side="left", anchor="n")
        right = ttk.Frame(tab, padding=(12, 0, 0, 0))
        right.pack(side="left", fill="both", expand=True)

        board = ttk.LabelFrame(right, text="Trading Board", padding=6)
        board.pack(fill="x")
        row = ttk.Frame(board)
        row.pack(anchor="w")
        ttk.Label(row, text="Wants a").pack(side="left")
        self.wanted_type = ttk.Combobox(row, state="readonly", width=10, values=[name for _, name in wanted_types()])
        self.wanted_type.current(0)
        self.wanted_type.pack(side="left", padx=4)
        ttk.Label(row, text="type Pokémon in return").pack(side="left")
        ttk.Label(board, text="The station in the Union Room: name, gender, ID, secret ID").pack(anchor="w", pady=(8, 2))
        row = ttk.Frame(board)
        row.pack(anchor="w")
        self.trainer_name = tk.StringVar(value="STATION")
        self.trainer_id = tk.StringVar(value="4660")
        self.secret_id = tk.StringVar(value="22136")
        ttk.Entry(row, width=9, textvariable=self.trainer_name).pack(side="left")
        self.trainer_gender = ttk.Combobox(row, state="readonly", width=3, values=["♂", "♀"])
        self.trainer_gender.current(0)
        self.trainer_gender.pack(side="left", padx=4)
        ttk.Spinbox(row, from_=0, to=65535, width=6, textvariable=self.trainer_id).pack(side="left", padx=(4, 4))
        ttk.Spinbox(row, from_=0, to=65535, width=6, textvariable=self.secret_id).pack(side="left")
        ttk.Button(board, text="Make the station the Pokémon's OT", command=self.trainer_to_ot).pack(anchor="w", pady=(4, 0))

        row = ttk.Frame(board)
        row.pack(anchor="w", pady=(10, 0))
        self.offer_button = ttk.Button(row, text="Put on the board", command=self.send_offer)
        self.offer_button.pack(side="left")
        ttk.Button(row, text="Take off the board", command=lambda: self.send_and_refresh("P drop")).pack(side="left", padx=(8, 0))
        self.offer_keep = tk.BooleanVar(value=False)
        ttk.Checkbutton(board, text="Stay on the board after a trade (otherwise one trade per send)", variable=self.offer_keep,
                        command=lambda: self.send_and_refresh("P keep %d" % self.offer_keep.get())).pack(anchor="w", pady=(8, 0))
        self.board_text = ttk.Label(board, text="")
        self.board_text.pack(anchor="w", pady=(8, 0))
        self.trade_text = ttk.Label(board, text="", foreground=MESSAGE_COLOUR)
        self.trade_text.pack(anchor="w")
        self.offer_note = ttk.Label(board, text="", foreground=NOTE_COLOUR, wraplength=400, justify="left")
        self.offer_note.pack(anchor="w", pady=(6, 0))
        self.offer_message = ttk.Label(board, text="", foreground=MESSAGE_COLOUR, wraplength=400, justify="left")
        self.offer_message.pack(anchor="w", pady=(6, 0))

        received = ttk.LabelFrame(right, text="Pokémon received in trades", padding=6)
        received.pack(fill="both", expand=True, pady=(8, 0))
        ttk.Label(received, text="Each one is also saved as a .pk3 in the folder %s" % RECEIVED_FOLDER, wraplength=330).pack(anchor="w")
        self.received_list = tk.Listbox(received, height=7, exportselection=False)
        self.received_list.pack(fill="both", expand=True, pady=(4, 4))
        row = ttk.Frame(received)
        row.pack(anchor="w")
        ttk.Button(row, text="Into the creator", command=self.received_to_creator).pack(side="left")
        ttk.Button(row, text="Save .pk3…", command=self.save_selected).pack(side="left", padx=(6, 0))
        ttk.Button(row, text="Load a .pk3…", command=self.load_pk3).pack(side="left", padx=(6, 0))
        self.offer_edited()

    def trainer(self):
        """Raises ValueError if a trainer field is wrong."""
        try:
            trainer_id, secret_id = int(self.trainer_id.get()), int(self.secret_id.get())
        except ValueError:
            raise ValueError("the trainer ID and secret ID must be numbers")
        name = self.trainer_name.get().strip()
        problems = trainer_problems(name, trainer_id, secret_id)
        if problems:
            raise ValueError("; ".join(problems))
        return name, trainer_id, secret_id, self.trainer_gender.current()

    def trainer_to_ot(self):
        try:
            self.offer_editor.set_trainer(*self.trainer())
        except ValueError as problem:
            self.offer_message.configure(text=str(problem))

    def offer_edited(self):
        if not hasattr(self, "offer_note"):                     # called while the tab is still being built
            return
        mon = self.offer_editor.pokemon()
        self.offer_note.configure(text="\n".join(offer_notes(mon)))
        self.offer_button.state(["!disabled"] if self.link and not mon.problems() else ["disabled"])

    def send_offer(self):
        mon = self.offer_editor.pokemon()
        if mon.problems():
            return
        try:
            trainer = self.trainer()
        except ValueError as problem:
            self.offer_message.configure(text=str(problem))
            return
        wanted = wanted_types()[self.wanted_type.current()][0]
        self.start_upload(offer_lines(mon, wanted, trainer), "offer", mon.board_name())

    def pokemon_received(self, line):
        """An M line: save the traded Pokémon before anything else."""
        decoded = received_pokemon(line)
        if not decoded:
            self.offer_message.configure(text="A Pokémon line came in cut short: " + line[:40])
            return
        raw = bytes.fromhex(line[2:].strip())
        mon, checksum_ok = decoded
        path = save_received(raw, mon)
        self.received.append((raw, mon))
        self.received_list.insert("end", mon.summary() + ("" if checksum_ok else "   (checksum wrong: a Bad Egg)"))
        self.offer_message.configure(text="Received %s, saved to %s" % (mon.summary(), path))

    def selected_received(self):
        index = self.received_list.curselection()
        return self.received[index[0]] if index else None

    def received_to_creator(self):
        picked = self.selected_received()
        if not picked:
            return
        if not is_species(picked[1].species):
            self.offer_message.configure(text="That trade-in is a Bad Egg, not a real Pokémon: the creator can't load it.")
            return
        self.offer_editor.show(picked[1])

    def save_selected(self):
        picked = self.selected_received()
        if not picked:
            return
        path = filedialog.asksaveasfilename(defaultextension=".pk3", initialfile=picked[1].board_name() + ".pk3",
                                            filetypes=[("Gen 3 Pokémon", "*.pk3")])
        if path:
            with open(path, "wb") as f:
                f.write(pk3_from_game(picked[0]))

    def load_pk3(self):
        path = filedialog.askopenfilename(filetypes=[("Gen 3 Pokémon", "*.pk3 *.ek3"), ("All files", "*.*")])
        if not path:
            return
        with open(path, "rb") as f:
            raw = f.read()
        if len(raw) not in (80, 100):
            self.offer_message.configure(text="%s is %d bytes: a Gen 3 Pokémon is 80 or 100" % (path, len(raw)))
            return
        mon, checksum_ok = Pokemon.decode(raw)
        if not is_species(mon.species):
            self.offer_message.configure(text="%s holds no FireRed Pokémon (species %d): not loaded." % (path, mon.species))
            return
        self.offer_editor.show(mon)
        self.offer_message.configure(text="Loaded %s%s" % (mon.summary(), "" if checksum_ok else " (its checksum was wrong)"))

    def start_upload(self, lines, kind, name):
        if not self.link or self.uploading:
            return
        self.uploading = True
        self.upload = list(lines)
        self.upload_kind = kind
        self.upload_message().configure(text="Sending %s…" % name)
        self.link.send(self.upload.pop(0))

    def upload_message(self):
        return self.event_message if self.upload_kind == "gift" else self.offer_message

    def reply_received(self, line):
        """Each OK sends the next upload line, the commit's reply ends the upload."""
        if not self.uploading:
            return
        if line.startswith("ERR"):
            self.upload = []
            self.uploading = False
            self.upload_message().configure(text="The board refused the upload: " + line)
        elif self.upload:
            self.link.send(self.upload.pop(0))
        else:
            self.uploading = False
            self.upload_message().configure(text=UPLOAD_REPLIES.get((self.upload_kind, line), line))
            if self.link:
                self.link.send("S")

    def drain_lines(self):
        """Runs every 50 ms. A line that throws mustn't stop it."""
        try:
            while True:
                try:
                    line = self.lines.get_nowait()
                except queue.Empty:
                    break
                self.handle_line(line)
        finally:
            self.after(50, self.drain_lines)

    def handle_line(self, line):
        self.log_line(line)
        try:
            if line.startswith("S "):
                self.show_status(parse_status(line))
            elif line.startswith(("OK", "ERR")):
                self.reply_received(line)
            elif line.startswith("M "):
                self.pokemon_received(line)
            elif line.startswith(("(could not open", "(the link to the board was lost")) and self.link:
                self.toggle_connection()
        except Exception as error:
            self.log_line("(the companion could not handle that line: %s)" % error)

    def quit_app(self):
        if self.link:
            self.link.close()
        self.destroy()


def main():
    if "--debug" in sys.argv:
        faulthandler.dump_traceback_later(5, repeat=True)
    App().mainloop()


if __name__ == "__main__":
    main()
