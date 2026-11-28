"""Wonder Cards and RAM scripts, and uploading them to the board.

    python -m companion.gifts --list
    python -m companion.gifts COM5 aurora [--keep]
"""
import re
import sys
from dataclasses import dataclass

import serial
from serial.tools import list_ports

from . import pokedata as data
from .pokemon import DEOXYS, MEW, encode_text, item_name, move_name, national_dex, species_name

WONDER_CARD_SIZE = 332
CARD_LINE_LENGTH = 40
CARD_FLAG_ID, CARD_ICON_SPECIES, CARD_ID_NUMBER, CARD_TYPE_AND_BG, CARD_MAX_STAMPS = 0, 2, 4, 8, 9
CARD_TEXT_LINES = (10, 50, 90, 130, 170, 210, 250, 290)
WONDER_CARD_FLAG_OFFSET = 1000
RAM_SCRIPT_MAX_SIZE = 995                                   # station.h
CHUNK_BYTES = 64


def gen3_text(text, length):
    return encode_text(text)[:length].ljust(length, b"\x00")


def build_card(flag_slot, icon_species, id_number, lines):
    card = bytearray(WONDER_CARD_SIZE)
    card[CARD_FLAG_ID:CARD_FLAG_ID + 2] = (WONDER_CARD_FLAG_OFFSET + flag_slot).to_bytes(2, "little")
    card[CARD_ICON_SPECIES:CARD_ICON_SPECIES + 2] = icon_species.to_bytes(2, "little")
    card[CARD_ID_NUMBER:CARD_ID_NUMBER + 4] = id_number.to_bytes(4, "little")
    card[CARD_TYPE_AND_BG] = 0
    card[CARD_MAX_STAMPS] = 0
    for offset, text in zip(CARD_TEXT_LINES, lines):
        card[offset:offset + CARD_LINE_LENGTH] = gen3_text(text, CARD_LINE_LENGTH)
    return bytes(card)


RAM_SCRIPT_END = bytes([0x02, 0, 0, 0])

RAM_SCRIPT_AURORA_TICKET = bytes([
    0x6A,                                   # lock
    0x5A,                                   # faceplayer
    0x1A, 0x00, 0x80, 0x73, 0x01,           # setorcopyvar VAR_0x8000, ITEM_AURORA_TICKET
    0x1A, 0x01, 0x80, 0x01, 0x00,           # setorcopyvar VAR_0x8001, 1
    0x09, 0x00,                             # callstd STD_OBTAIN_ITEM
    0x29, 0xA7, 0x02,                       # setflag FLAG_RECEIVED_AURORA_TICKET
    0x29, 0x4B, 0x08,                       # setflag FLAG_ENABLE_SHIP_BIRTH_ISLAND
    0x6C,                                   # release
    0x0D])                                  # endram

RAM_SCRIPT_MYSTIC_TICKET = bytes([
    0x6A,                                   # lock
    0x5A,                                   # faceplayer
    0x1A, 0x00, 0x80, 0x72, 0x01,           # setorcopyvar VAR_0x8000, ITEM_MYSTIC_TICKET
    0x1A, 0x01, 0x80, 0x01, 0x00,           # setorcopyvar VAR_0x8001, 1
    0x09, 0x00,                             # callstd STD_OBTAIN_ITEM
    0x29, 0xA8, 0x02,                       # setflag FLAG_RECEIVED_MYSTIC_TICKET
    0x29, 0x4A, 0x08,                       # setflag FLAG_ENABLE_SHIP_NAVEL_ROCK
    0x6C,                                   # release
    0x0D])                                  # endram


@dataclass
class Gift:
    name: str                               # 15 characters at most
    card: bytes
    ram_script: bytes
    lines: tuple
    what: str


def make_gift(name, flag_slot, icon_species, id_number, lines, ram_script, what):
    return Gift(name, build_card(flag_slot, icon_species, id_number, lines), ram_script, tuple(lines), what)


LIBRARY = {
    "test": make_gift("TEST-CARD", 3, 0, 1, [
        "TEST CARD",
        "from the agb015 station",
        "This card was delivered by a",
        "Renesas RA4M1 pretending to be",
        "an AGB-015 Wireless Adapter",
        "and a distribution station.",
        "Mystery Gift is working!",
        "librfu, STWI and LLSF, end to end"], RAM_SCRIPT_END,
        "A card with a message and nothing to collect"),
    "aurora": make_gift("AURORA-TICKET", 0, 410, 2, [   # SPECIES_DEOXYS
        "AURORA TICKET",
        "A ticket to BIRTH ISLAND",
        "Pick up the AURORA TICKET from the",
        "delivery man on the 2nd floor of",
        "any POKEMON CENTER, then show it",
        "to the sailor in VERMILION CITY.",
        "DEOXYS is waiting on BIRTH ISLAND.",
        "Delivered by the agb015 station"], RAM_SCRIPT_AURORA_TICKET,
        "The AURORA TICKET from the delivery man: Deoxys on Birth Island"),
    "mystic": make_gift("MYSTIC-TICKET", 1, 250, 3, [   # SPECIES_HO_OH
        "MYSTIC TICKET",
        "A ticket to NAVEL ROCK",
        "Pick up the MYSTIC TICKET from the",
        "delivery man on the 2nd floor of",
        "any POKEMON CENTER, then show it",
        "to the sailor in VERMILION CITY.",
        "LUGIA and HO-OH wait on NAVEL ROCK.",
        "Delivered by the agb015 station"], RAM_SCRIPT_MYSTIC_TICKET,
        "The MYSTIC TICKET from the delivery man: Lugia and Ho-Oh on Navel Rock"),
}


# script commands, data/script_cmd_table.inc
END, CALLSTD, SUBVAR, SETORCOPYVAR, COMPARE_VAR_TO_VALUE, SETFLAG, CHECKFLAG = 0x02, 0x09, 0x18, 0x1A, 0x21, 0x29, 0x2B
PLAYFANFARE, WAITFANFARE, GETPARTYSIZE, FACEPLAYER, WAITMESSAGE = 0x31, 0x32, 0x43, 0x5A, 0x66
LOCK, RELEASE, WAITBUTTONPRESS, GIVEMON, SETMONMOVE, ADDMONEY = 0x6A, 0x6C, 0x6D, 0x79, 0x7B, 0x90
SETVADDRESS, VGOTO_IF, VMESSAGE, TEXTCOLOR, SETMONMODERNFATEFULENCOUNTER = 0xB8, 0xBB, 0xBD, 0xC7, 0xCD
EQ = 1
VAR_RESULT = 0x800D
VAR_0x8000, VAR_0x8001 = 0x8000, 0x8001
STD_OBTAIN_ITEM = 0
PARTY_SIZE = 6
LAST_PARTY_MON = 7                          # past the end of the party: the last Pokémon
MUS_LEVEL_UP = 257
MUS_OBTAIN_ITEM = 258
MAX_MONEY = 999999
MAX_ITEM_QUANTITY = 999
NPC_TEXT_COLOR_NEUTRAL = 3
FLAG_MYSTERY_GIFT_DONE = 0x3D8              # cleared when a new Wonder Card is saved
FIRST_RECEIVED_GIFT_FLAG = 0x2A7            # FLAG_RECEIVED_AURORA_TICKET
POKEMON_GIFT_FLAG_SLOT = 4                  # FLAG_WONDER_CARD_UNUSED_2

GIFT_GREETING = r"Thanks for waiting!\pHere's your MYSTERY GIFT" + "\nfrom the agb015 station."
GIFT_RECEIVED = "{PLAYER} received %s!"
MONEY_RECEIVED = "{PLAYER} received ¥%d!"
GIFT_PARTY_FULL = r"Oh, your party is full.\pPlease make room in your party" + "\nand come back for your gift."
ITEM_BAG_FULL = "Oh, your BAG has no room for\nthe %s." + r"\pPlease make room and come back" + "\nfor your gift."
GIFT_THANKS = "Thank you for accessing the\nMYSTERY GIFT System."


def u16(value):
    return value.to_bytes(2, "little")


class RamScript:
    """A script that runs from wherever FireRed puts it: setvaddress 0 makes vgoto_if and vmessage
    addresses offsets from the start of the script.
    """

    def __init__(self):
        self.pieces = []
        self.labels = {}
        self.add(SETVADDRESS, bytes(4))

    def add(self, *values):
        for value in values:
            self.pieces.append(bytes([value]) if isinstance(value, int) else value)

    def label(self, name):
        self.labels[name] = sum(4 if isinstance(piece, str) else len(piece) for piece in self.pieces)

    def build(self):
        return b"".join(self.labels[p].to_bytes(4, "little") if isinstance(p, str) else p for p in self.pieces)


def pokemon_gift_script(mon):
    """FLAG_MYSTERY_GIFT_DONE set: thank you. Party full: make room, come back. Otherwise givemon and the moves."""
    moves = [m for m in mon.moves if m]
    script = RamScript()
    script.add(LOCK, FACEPLAYER)
    script.add(CHECKFLAG, u16(FLAG_MYSTERY_GIFT_DONE), VGOTO_IF, EQ, "thanks")
    script.add(GETPARTYSIZE, COMPARE_VAR_TO_VALUE, u16(VAR_RESULT), u16(PARTY_SIZE), VGOTO_IF, EQ, "party_full")
    script.add(VMESSAGE, "greeting_text", WAITMESSAGE, WAITBUTTONPRESS)
    script.add(GIVEMON, u16(mon.species), mon.level, u16(mon.held_item), bytes(9))
    for slot in range(4 if moves else 0):
        script.add(SETMONMOVE, LAST_PARTY_MON, slot, u16(moves[slot] if slot < len(moves) else 0))
    if mon.species in (MEW, DEOXYS):                # Mew and Deoxys only obey as fateful encounters
        script.add(GETPARTYSIZE, SUBVAR, u16(VAR_RESULT), u16(1), SETMONMODERNFATEFULENCOUNTER, u16(VAR_RESULT))
    script.add(SETFLAG, u16(FLAG_MYSTERY_GIFT_DONE), SETFLAG, u16(FIRST_RECEIVED_GIFT_FLAG + POKEMON_GIFT_FLAG_SLOT))
    script.add(TEXTCOLOR, NPC_TEXT_COLOR_NEUTRAL, PLAYFANFARE, u16(MUS_LEVEL_UP))
    script.add(VMESSAGE, "received_text", WAITMESSAGE, WAITFANFARE, WAITBUTTONPRESS, RELEASE, END)
    script.label("party_full")
    script.add(VMESSAGE, "party_full_text", WAITMESSAGE, WAITBUTTONPRESS, RELEASE, END)
    script.label("thanks")
    script.add(VMESSAGE, "thanks_text", WAITMESSAGE, WAITBUTTONPRESS, RELEASE, END)
    texts = {"greeting_text": GIFT_GREETING, "received_text": GIFT_RECEIVED % species_name(mon.species),
             "party_full_text": GIFT_PARTY_FULL, "thanks_text": GIFT_THANKS}
    for name, text in texts.items():
        script.label(name)
        script.add(encode_text(text))
    return script.build()


def pokemon_gift_lines(mon, title=""):
    name = (title or species_name(mon.species))[:CARD_LINE_LENGTH]
    subtitle = "Lv. %d" % mon.level + (", holding %s" % item_name(mon.held_item) if mon.held_item else "")
    moves = [move_name(m) for m in mon.moves if m]
    first_two = ", ".join(moves[:2])
    rest = ", ".join(moves[2:])
    if moves:
        knows = ["Knows " + first_two + ("," if rest else "."), rest + "." if rest else ""]
    else:
        knows = ["", ""]
    return [name, subtitle,
            "The delivery man on the 2nd floor", "of any POKEMON CENTER has it.", *knows,
            "One POKEMON for each card received", "Delivered by the agb015 station"]


def make_pokemon_gift(mon, title=""):
    problems = mon.problems(for_trade=False)
    if problems:
        raise ValueError("; ".join(problems))
    what = "%s at level %d" % (species_name(mon.species), mon.level)
    if mon.held_item:
        what += ", holding %s" % item_name(mon.held_item)
    if any(mon.moves):
        what += ", knowing " + ", ".join(move_name(m) for m in mon.moves if m)
    what += ": the delivery man hands it over; the player is its OT, givemon rolls its nature and IVs"
    script = pokemon_gift_script(mon)
    if len(script) > RAM_SCRIPT_MAX_SIZE:
        raise ValueError("the script is %d bytes, the station keeps %d" % (len(script), RAM_SCRIPT_MAX_SIZE))
    return make_gift(mon.board_name(), POKEMON_GIFT_FLAG_SLOT, mon.species, national_dex(mon.species),
                     pokemon_gift_lines(mon, title), script, what)


def money_gift_script(amount):
    script = RamScript()
    script.add(LOCK, FACEPLAYER)
    script.add(CHECKFLAG, u16(FLAG_MYSTERY_GIFT_DONE), VGOTO_IF, EQ, "thanks")
    script.add(VMESSAGE, "greeting_text", WAITMESSAGE, WAITBUTTONPRESS)
    script.add(ADDMONEY, amount.to_bytes(4, "little"), 0)
    script.add(SETFLAG, u16(FLAG_MYSTERY_GIFT_DONE), SETFLAG, u16(FIRST_RECEIVED_GIFT_FLAG + POKEMON_GIFT_FLAG_SLOT))
    script.add(TEXTCOLOR, NPC_TEXT_COLOR_NEUTRAL, PLAYFANFARE, u16(MUS_OBTAIN_ITEM))
    script.add(VMESSAGE, "received_text", WAITMESSAGE, WAITFANFARE, WAITBUTTONPRESS, RELEASE, END)
    script.label("thanks")
    script.add(VMESSAGE, "thanks_text", WAITMESSAGE, WAITBUTTONPRESS, RELEASE, END)
    texts = {"greeting_text": GIFT_GREETING, "received_text": MONEY_RECEIVED % amount, "thanks_text": GIFT_THANKS}
    for name, text in texts.items():
        script.label(name)
        script.add(encode_text(text))
    return script.build()


def money_gift_lines(amount, title=""):
    name = (title or "MONEY GIFT")[:CARD_LINE_LENGTH]
    return [name, "¥%d" % amount,
            "The delivery man on the 2nd floor", "of any POKEMON CENTER has it.",
            "Your wallet holds ¥%d at most." % MAX_MONEY, "",
            "One payment for each card received", "Delivered by the agb015 station"]


def make_money_gift(amount, title=""):
    if not 1 <= amount <= MAX_MONEY:
        raise ValueError("the amount must be 1 to %d" % MAX_MONEY)
    what = "¥%d from the delivery man, into the player's wallet (¥ is the POKé DOLLAR sign in the game)" % amount
    return make_gift("MONEY-%d" % amount, POKEMON_GIFT_FLAG_SLOT, 0, 2000 + amount % 1000,
                     money_gift_lines(amount, title), money_gift_script(amount), what)


NOT_IN_FIRERED = {259, 266, *range(268, 280), *range(281, 289)}   # Ruby/Sapphire key items
TICKETS = {370, 371}
POCKET_NAMES = {1: "ITEMS POCKET", 2: "KEY ITEMS POCKET", 3: "POKé BALLS POCKET", 4: "TM CASE", 5: "BERRY POUCH"}


def can_give(item):
    return 0 < item < len(data.ITEMS) and not data.ITEMS[item].startswith("?") and item not in NOT_IN_FIRERED | TICKETS


def gift_items():
    return sorted(((item, name) for item, name in enumerate(data.ITEMS) if can_give(item)), key=lambda choice: choice[1])


def one_only(item):
    return data.ITEM_IMPORTANCE[item] > 0


def item_label(item, quantity):
    return item_name(item) + (" ×%d" % quantity if quantity > 1 else "")


def item_gift_script(item, quantity):
    """Std_ObtainItem leaves VAR_RESULT at 0 when the bag is full; the script then stays for the next visit."""
    script = RamScript()
    script.add(LOCK, FACEPLAYER)
    script.add(CHECKFLAG, u16(FLAG_MYSTERY_GIFT_DONE), VGOTO_IF, EQ, "thanks")
    script.add(VMESSAGE, "greeting_text", WAITMESSAGE, WAITBUTTONPRESS)
    script.add(SETORCOPYVAR, u16(VAR_0x8000), u16(item), SETORCOPYVAR, u16(VAR_0x8001), u16(quantity), CALLSTD, STD_OBTAIN_ITEM)
    script.add(COMPARE_VAR_TO_VALUE, u16(VAR_RESULT), u16(0), VGOTO_IF, EQ, "bag_full")
    script.add(SETFLAG, u16(FLAG_MYSTERY_GIFT_DONE), SETFLAG, u16(FIRST_RECEIVED_GIFT_FLAG + POKEMON_GIFT_FLAG_SLOT))
    script.add(RELEASE, END)
    script.label("bag_full")
    script.add(VMESSAGE, "bag_full_text", WAITMESSAGE, WAITBUTTONPRESS, RELEASE, END)
    script.label("thanks")
    script.add(VMESSAGE, "thanks_text", WAITMESSAGE, WAITBUTTONPRESS, RELEASE, END)
    texts = {"greeting_text": GIFT_GREETING, "bag_full_text": ITEM_BAG_FULL % item_label(item, quantity),
             "thanks_text": GIFT_THANKS}
    for name, text in texts.items():
        script.label(name)
        script.add(encode_text(text))
    return script.build()


def item_gift_lines(item, quantity, title=""):
    name = (title or "ITEM GIFT")[:CARD_LINE_LENGTH]
    return [name, item_label(item, quantity),
            "The delivery man on the 2nd floor", "of any POKEMON CENTER has it.",
            "If your BAG has no room for it,", "he keeps it until you make room.",
            "One delivery for each card received", "Delivered by the agb015 station"]


def item_board_name(item, quantity):
    name = re.sub(r"[^A-Z0-9.]+", "-", item_name(item).replace("é", "E")).strip("-")
    times = "-x%d" % quantity
    return name[:15 - len(times)] + times


def make_item_gift(item, quantity, title=""):
    if item in TICKETS:
        raise ValueError("a ticket needs the ship's flag as well: send the library's AURORA-TICKET or MYSTIC-TICKET")
    if not can_give(item):
        raise ValueError("%s isn't an item FireRed hands out" % item_name(item))
    if not 1 <= quantity <= MAX_ITEM_QUANTITY:
        raise ValueError("the quantity must be 1 to %d" % MAX_ITEM_QUANTITY)
    if one_only(item) and quantity > 1:
        raise ValueError("%s comes one at a time, like every key item and HM" % item_name(item))
    what = "%s from the delivery man, into the %s of the player's BAG" % (item_label(item, quantity),
                                                                          POCKET_NAMES[data.ITEM_POCKETS[item]])
    return make_gift(item_board_name(item, quantity), POKEMON_GIFT_FLAG_SLOT, 0, 3000 + item,
                     item_gift_lines(item, quantity, title), item_gift_script(item, quantity), what)


def upload_lines(gift):
    lines = ["G begin %s %d" % (gift.name, len(gift.ram_script))]
    for what, data in (("card", gift.card), ("script", gift.ram_script)):
        for offset in range(0, len(data), CHUNK_BYTES):
            lines.append("G %s %d %s" % (what, offset, data[offset:offset + CHUNK_BYTES].hex()))
    lines.append("G commit")
    return lines


class Board:
    """Sends one line and waits for its reply, passing other lines to on_other_line."""

    def __init__(self, port, on_other_line=print):
        self.serial = serial.Serial(port, 115200, timeout=5)
        self.on_other_line = on_other_line

    def command(self, line):
        expected = ("S ",) if line.startswith("S") else ("OK", "ERR")
        self.serial.write((line + "\n").encode())
        while True:
            reply = self.serial.readline().decode(errors="replace").rstrip("\n")
            if not reply:
                raise TimeoutError("no reply to " + line)
            if reply.startswith(expected):
                return reply
            self.on_other_line(reply)

    def upload(self, gift, keep=None):
        lines = upload_lines(gift)
        if keep is not None:
            lines.insert(0, "G keep %d" % keep)
        for line in lines:
            reply = self.command(line)
            if reply.startswith("ERR bad line"):
                raise RuntimeError("the board's firmware does not know the G commands: flash the build with console_commands.c from this package")
            if not reply.startswith("OK"):
                raise RuntimeError("%s -> %s" % (line, reply))
        return reply

def main(argv):
    if "--list" in argv or len(argv) < 2:
        for key, gift in LIBRARY.items():
            print("%-8s %-15s card %d bytes, script %d bytes" % (key, gift.name, len(gift.card), len(gift.ram_script)))
        return 0 if "--list" in argv else 2
    try:
        board = Board(argv[0])
    except serial.SerialException as error:
        print(error)
        print("ports on this PC:", ", ".join("%s (%s)" % (p.device, p.description) for p in list_ports.comports()) or "none")
        return 1
    reply = board.upload(LIBRARY[argv[1]], keep=1 if "--keep" in argv else 0)
    print(reply)
    print(board.command("S"))
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
