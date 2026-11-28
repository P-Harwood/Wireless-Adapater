"""The Pokémon creator used on both tabs.

    PokemonEditor(parent, full=False)   Events tab: species, level, held item, moves
    PokemonEditor(parent, full=True)    Trade tab: everything
"""
import copy
import re
import tkinter as tk
from tkinter import ttk

from . import pokedata as data
from .pokemon import (BALLS, DEOXYS, MEW, METLOC_FATEFUL_ENCOUNTER, NATURE_EFFECTS, STAT_NAMES, Pokemon, ability_name,
                      can_encode, has_two_abilities, has_two_genders, gender_ratio, is_species, level_up_moves,
                      met_location_name)

PROBLEM_COLOUR = "#c0241a"
STAT_SHORT = ("ATK", "DEF", "SPE", "SPA", "SPD")


def nature_label(nature):
    effects = NATURE_EFFECTS[nature]
    if not any(effects):
        return data.NATURES[nature]
    return "%s (+%s -%s)" % (data.NATURES[nature], STAT_SHORT[effects.index(1)], STAT_SHORT[effects.index(-1)])


def unique_labels(choices):
    seen = {}
    out = []
    for value, label in choices:
        seen[label] = seen.get(label, 0) + 1
        out.append((value, label if seen[label] == 1 else "%s (%d)" % (label, seen[label])))
    return out


SPECIES_CHOICES = sorted(((i, "%03d %s" % (s[1], s[0])) for i, s in enumerate(data.SPECIES) if s), key=lambda c: c[1])
MOVE_CHOICES = [(0, "-")] + sorted(((i, m[0]) for i, m in enumerate(data.MOVES) if i), key=lambda c: c[1])
ITEM_CHOICES = [(0, "NONE")] + sorted(((i, n) for i, n in enumerate(data.ITEMS) if i and not n.startswith("?") and can_encode(n)), key=lambda c: c[1])
MET_CHOICES = unique_labels([(METLOC_FATEFUL_ENCOUNTER, met_location_name(METLOC_FATEFUL_ENCOUNTER))] + sorted(data.MET_LOCATIONS.items()))


class SearchBox(ttk.Combobox):
    """A combobox that narrows its list as you type."""

    def __init__(self, parent, choices, on_change, width=18):
        self.labels = [label for _, label in choices]
        self.value_of = {label: value for value, label in choices}
        self.label_of = {value: label for value, label in choices}
        self.name_of = {label: re.sub(r"^\d+ ", "", label).upper() for label in self.labels}
        self.on_change = on_change
        self.chosen = choices[0][0]
        super().__init__(parent, values=self.labels, width=width)
        self.bind("<KeyRelease>", self.narrow)
        self.bind("<<ComboboxSelected>>", self.settle)
        self.bind("<Return>", self.settle)
        self.bind("<FocusOut>", self.settle)

    def narrow(self, event):
        if event.keysym in ("Up", "Down", "Return", "Escape", "Tab"):
            return
        text = self.get().upper()
        self["values"] = [label for label in self.labels if text in label.upper()] or self.labels

    def dropdown_open(self):
        try:
            return bool(self.tk.call("winfo", "ismapped", self.tk.call("ttk::combobox::PopdownWindow", self)))
        except tk.TclError:
            return False

    def best_match(self, text):
        for fits in (lambda name: name == text, lambda name: name.startswith(text), lambda name: text in name):
            for label in self.labels:
                if fits(self.name_of[label]):
                    return label
        return None

    def settle(self, event=None):
        if event is not None and event.type == tk.EventType.FocusOut and self.dropdown_open():
            return
        text = self.get().strip().upper()
        label = self.get() if self.get() in self.value_of else (self.best_match(text) if text else None)
        self["values"] = self.labels
        if label is None:
            self.set(self.label_of.get(self.chosen, str(self.chosen)))
            return
        self.set(label)
        if self.value_of[label] != self.chosen:
            self.chosen = self.value_of[label]
            self.on_change()

    def value(self):
        return self.chosen

    def show(self, value):
        self.chosen = value
        self.set(self.label_of.get(value, str(value)))


class PokemonEditor(ttk.Frame):
    def __init__(self, parent, full, on_change=lambda: None):
        super().__init__(parent)
        self.full = full
        self.on_change = on_change
        self.loading = False
        self.asked = (0, "M", False, 0)             # nature, gender, shiny, ability slot
        self.mon = Pokemon(species=25, level=25 if full else 10)
        self.build_basics()
        if full:
            self.build_personality()
            self.build_stats()
            self.build_origins()
        self.problem_label = ttk.Label(self, foreground=PROBLEM_COLOUR, wraplength=560, justify="left")
        self.problem_label.pack(anchor="w", pady=(6, 0))
        if full:
            self.mon.fateful = False
            self.mon.set_personality(nature=0, gender="M")
        self.mon.moves = level_up_moves(self.mon.species, self.mon.level)
        self.show(self.mon)

    def number(self, parent, low, high, width, on_change):
        text = tk.StringVar()
        box = ttk.Spinbox(parent, from_=low, to=high, width=width, textvariable=text)

        def changed(*_):
            try:
                value = int(text.get())
            except ValueError:
                return
            if low <= value <= high and not self.loading:
                on_change(value)
        text.trace_add("write", changed)
        box.text = text
        return box

    def text_field(self, parent, width, on_change):
        text = tk.StringVar()
        entry = ttk.Entry(parent, width=width, textvariable=text)
        text.trace_add("write", lambda *_: None if self.loading else on_change(text.get()))
        entry.text = text
        return entry

    def check(self, parent, label, on_change):
        flag = tk.BooleanVar()
        button = ttk.Checkbutton(parent, text=label, variable=flag, command=lambda: on_change(flag.get()))
        button.flag = flag
        return button

    def build_basics(self):
        box = ttk.LabelFrame(self, text="Pokémon", padding=6)
        box.pack(fill="x")
        ttk.Label(box, text="Species").grid(row=0, column=0, sticky="w")
        self.species_box = SearchBox(box, SPECIES_CHOICES, self.species_changed, width=16)
        self.species_box.grid(row=0, column=1, sticky="w", padx=(4, 12))
        ttk.Label(box, text="Level").grid(row=0, column=2, sticky="w")
        self.level_box = self.number(box, 1, 100, 4, self.level_changed)
        self.level_box.grid(row=0, column=3, sticky="w", padx=(4, 12))
        ttk.Label(box, text="Held item").grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.item_box = SearchBox(box, ITEM_CHOICES, self.item_changed, width=16)
        self.item_box.grid(row=1, column=1, sticky="w", padx=(4, 12), pady=(4, 0))
        if self.full:
            ttk.Label(box, text="Nickname").grid(row=0, column=4, sticky="w")
            self.nickname_box = self.text_field(box, 12, self.nickname_changed)
            self.nickname_box.grid(row=0, column=5, sticky="w", padx=(4, 0))
            ttk.Label(box, text="Ball").grid(row=1, column=2, sticky="w", pady=(4, 0))
            self.ball_box = ttk.Combobox(box, state="readonly", width=13, values=list(BALLS.values()))
            self.ball_box.grid(row=1, column=3, columnspan=2, sticky="w", padx=(4, 12), pady=(4, 0))
            self.ball_box.bind("<<ComboboxSelected>>", lambda e: self.set_field("ball", list(BALLS)[self.ball_box.current()]))

        moves = ttk.Frame(box)
        moves.grid(row=2, column=0, columnspan=6, sticky="w", pady=(6, 0))
        ttk.Label(moves, text="Moves").grid(row=0, column=0, sticky="w")
        self.move_boxes = []
        for slot in range(4):
            move_box = SearchBox(moves, MOVE_CHOICES, self.moves_changed, width=14)
            move_box.grid(row=slot // 2, column=1 + slot % 2, sticky="w", padx=(4, 4), pady=1)
            self.move_boxes.append(move_box)
        ttk.Button(moves, text="Level-up moves", command=self.reset_moves).grid(row=0, column=3, sticky="w", padx=(8, 0))

    def build_personality(self):
        box = ttk.LabelFrame(self, text="Nature, gender, ability", padding=6)
        box.pack(fill="x", pady=(6, 0))
        self.nature_box = ttk.Combobox(box, state="readonly", width=20, values=[nature_label(n) for n in range(25)])
        self.nature_box.grid(row=0, column=0, sticky="w")
        self.gender_box = ttk.Combobox(box, state="readonly", width=11)
        self.gender_box.grid(row=0, column=1, sticky="w", padx=(8, 0))
        self.ability_box = ttk.Combobox(box, state="readonly", width=14)
        self.ability_box.grid(row=0, column=2, sticky="w", padx=(8, 0))
        for widget in (self.nature_box, self.gender_box, self.ability_box):
            widget.bind("<<ComboboxSelected>>", lambda e: self.personality_asked())
        self.shiny_box = self.check(box, "Shiny", lambda on: self.personality_asked())
        self.shiny_box.grid(row=0, column=3, sticky="w", padx=(8, 0))
        self.personality_text = ttk.Label(box, text="")
        self.personality_text.grid(row=1, column=0, columnspan=3, sticky="w", pady=(4, 0))
        ttk.Button(box, text="Another personality", command=self.reroll).grid(row=1, column=3, sticky="w", padx=(8, 0), pady=(4, 0))

    def build_stats(self):
        box = ttk.LabelFrame(self, text="IVs, EVs and stats", padding=6)
        box.pack(fill="x", pady=(6, 0))
        self.iv_boxes, self.ev_boxes, self.stat_texts = [], [], []
        for column, name in enumerate(STAT_NAMES):
            ttk.Label(box, text=name).grid(row=0, column=column + 1, padx=3)
            iv = self.number(box, 0, 31, 4, lambda value, i=column: self.set_list("ivs", i, value))
            ev = self.number(box, 0, 255, 4, lambda value, i=column: self.set_list("evs", i, value))
            iv.grid(row=1, column=column + 1, padx=3)
            ev.grid(row=2, column=column + 1, padx=3)
            stat = ttk.Label(box, text="", width=5, anchor="center")
            stat.grid(row=3, column=column + 1)
            self.iv_boxes.append(iv)
            self.ev_boxes.append(ev)
            self.stat_texts.append(stat)
        for row, name in ((1, "IV"), (2, "EV"), (3, "Stat")):
            ttk.Label(box, text=name).grid(row=row, column=0, sticky="w")
        self.ev_total = ttk.Label(box, text="")
        self.ev_total.grid(row=2, column=7, sticky="w", padx=(8, 0))

    def build_origins(self):
        box = ttk.LabelFrame(self, text="Original trainer and origins", padding=6)
        box.pack(fill="x", pady=(6, 0))
        ttk.Label(box, text="OT").grid(row=0, column=0, sticky="w")
        self.ot_box = self.text_field(box, 9, lambda text: self.set_field("ot_name", text))
        self.ot_box.grid(row=0, column=1, sticky="w", padx=(4, 8))
        self.ot_gender_box = ttk.Combobox(box, state="readonly", width=3, values=["♂", "♀"])
        self.ot_gender_box.grid(row=0, column=2, sticky="w")
        self.ot_gender_box.bind("<<ComboboxSelected>>", lambda e: self.set_field("ot_gender", self.ot_gender_box.current()))
        ttk.Label(box, text="ID").grid(row=0, column=3, sticky="w", padx=(8, 0))
        self.tid_box = self.number(box, 0, 65535, 6, lambda value: self.set_field("trainer_id", value, personality=True))
        self.tid_box.grid(row=0, column=4, sticky="w", padx=(4, 8))
        ttk.Label(box, text="Secret ID").grid(row=0, column=5, sticky="w")
        self.sid_box = self.number(box, 0, 65535, 6, lambda value: self.set_field("secret_id", value, personality=True))
        self.sid_box.grid(row=0, column=6, sticky="w", padx=(4, 0))
        ttk.Label(box, text="Met at").grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.met_box = SearchBox(box, MET_CHOICES, lambda: self.set_field("met_location", self.met_box.value()), width=20)
        self.met_box.grid(row=1, column=1, columnspan=3, sticky="w", padx=(4, 8), pady=(4, 0))
        ttk.Label(box, text="Met level").grid(row=1, column=4, sticky="w", pady=(4, 0))
        self.met_level_box = self.number(box, 0, 100, 4, lambda value: self.set_field("met_level", value))
        self.met_level_box.grid(row=1, column=5, sticky="w", padx=(4, 8), pady=(4, 0))
        ttk.Label(box, text="Friendship").grid(row=2, column=0, sticky="w", pady=(4, 0))
        self.friendship_box = self.number(box, 0, 255, 4, lambda value: self.set_field("friendship", value))
        self.friendship_box.grid(row=2, column=1, sticky="w", padx=(4, 8), pady=(4, 0))
        self.fateful_box = self.check(box, "Fateful flag (Mew and Deoxys need it)", lambda on: self.set_field("fateful", on))
        self.fateful_box.grid(row=2, column=2, columnspan=3, sticky="w", pady=(4, 0))

    def set_field(self, name, value, personality=False):
        if self.loading:
            return
        setattr(self.mon, name, value)
        self.edited(personality)

    def set_list(self, name, index, value):
        getattr(self.mon, name)[index] = value
        self.edited()

    def species_changed(self):
        species = self.species_box.value()
        self.mon.species = species
        self.mon.moves = level_up_moves(species, self.mon.level)
        if species in (MEW, DEOXYS):
            self.mon.fateful = True
        self.show(self.mon, keep_personality=False)

    def level_changed(self, level):
        following = [m for m in self.mon.moves if m] == level_up_moves(self.mon.species, self.mon.level)
        self.mon.level = level
        if following:
            self.mon.moves = level_up_moves(self.mon.species, level)
            self.show_moves()
        self.edited()

    def item_changed(self):
        self.mon.held_item = self.item_box.value()
        self.edited()

    def nickname_changed(self, text):
        self.mon.nickname = text.strip()
        self.edited()

    def moves_changed(self):
        self.mon.moves = [box.value() for box in self.move_boxes if box.value()]
        self.show_moves()
        self.edited()

    def reset_moves(self):
        self.mon.moves = level_up_moves(self.mon.species, self.mon.level)
        self.show_moves()
        self.edited()

    def personality_asked(self):
        gender = "F" if self.gender_box.get() == "♀" else "M" if self.gender_box.get() == "♂" else self.asked[1]
        self.asked = (self.nature_box.current(), gender, self.shiny_box.flag.get(), max(self.ability_box.current(), 0))
        self.edited(personality=True)

    def reroll(self):
        self.mon.set_personality(*self.asked)
        self.edited()

    def set_trainer(self, name, trainer_id, secret_id, gender):
        self.mon.ot_name, self.mon.trainer_id, self.mon.secret_id, self.mon.ot_gender = name, trainer_id, secret_id, gender
        self.loading = True
        self.ot_box.text.set(name)
        self.tid_box.text.set(str(trainer_id))
        self.sid_box.text.set(str(secret_id))
        self.ot_gender_box.current(gender)
        self.loading = False
        self.edited(personality=True)

    def edited(self, personality=False):
        if self.loading:
            return
        if personality and self.full and not self.mon.personality_gives(*self.asked):
            self.mon.set_personality(*self.asked)
        self.show_derived()
        self.on_change()

    def show(self, mon, keep_personality=True):
        """keep_personality=False finds a new personality that still gives what was asked for."""
        self.mon = copy.deepcopy(mon)
        if keep_personality:
            gender = self.mon.gender if self.mon.gender in ("M", "F") else self.asked[1]
            self.asked = (self.mon.nature, gender, self.mon.shiny, self.mon.ability_slot)
        self.loading = True
        self.species_box.show(self.mon.species)
        self.level_box.text.set(str(self.mon.level))
        self.item_box.show(self.mon.held_item)
        self.show_moves()
        if self.full:
            self.nickname_box.text.set(self.mon.nickname)
            self.ball_box.set(BALLS.get(self.mon.ball, "?"))
            self.show_personality_choices()
            for i in range(6):
                self.iv_boxes[i].text.set(str(self.mon.ivs[i]))
                self.ev_boxes[i].text.set(str(self.mon.evs[i]))
            self.ot_box.text.set(self.mon.ot_name)
            self.ot_gender_box.current(self.mon.ot_gender)
            self.tid_box.text.set(str(self.mon.trainer_id))
            self.sid_box.text.set(str(self.mon.secret_id))
            self.met_box.show(self.mon.met_location)
            friendship = data.SPECIES[self.mon.species][7] if self.mon.friendship < 0 else self.mon.friendship
            self.friendship_box.text.set(str(friendship))
            self.fateful_box.flag.set(self.mon.fateful)
        self.loading = False
        if self.full and not keep_personality:
            self.edited(personality=True)
        else:
            self.show_derived()
            self.on_change()

    def show_moves(self):
        moves = self.mon.final_moves() if self.mon.moves else [0, 0, 0, 0]
        for box, move in zip(self.move_boxes, moves):
            box.show(move)

    def show_personality_choices(self):
        species = self.mon.species
        ratio = gender_ratio(species)
        if has_two_genders(species):
            self.gender_box.configure(values=["♂", "♀"], state="readonly")
            self.gender_box.set("♀" if self.mon.gender == "F" else "♂")
        else:
            self.gender_box.configure(values=[], state="disabled")
            self.gender_box.set({0: "♂ only", 254: "♀ only"}.get(ratio, "genderless"))
        abilities = [ability_name(species, 0)] + ([ability_name(species, 1)] if has_two_abilities(species) else [])
        self.ability_box.configure(values=abilities, state="readonly" if len(abilities) == 2 else "disabled")
        self.ability_box.current(self.mon.ability_slot if len(abilities) == 2 else 0)
        self.nature_box.current(self.mon.nature)
        self.shiny_box.flag.set(self.mon.shiny)

    def show_derived(self):
        if self.full:
            self.loading = True
            self.show_personality_choices()
            if self.mon.met_level < 0:
                self.met_level_box.text.set(str(self.mon.level))
            else:
                self.met_level_box.text.set(str(self.mon.met_level))
            self.loading = False
            for text, value in zip(self.stat_texts, self.mon.stats()):
                text.configure(text=str(value))
            self.ev_total.configure(text="total %d / 510" % sum(self.mon.evs))
            self.personality_text.configure(text="Personality %08X%s" % (self.mon.personality, ", shiny" if self.mon.shiny else ""))
        problems = self.mon.problems(for_trade=self.full) if is_species(self.mon.species) else ["pick a species"]
        self.problem_label.configure(text="\n".join(problems))

    def pokemon(self):
        return copy.deepcopy(self.mon)
