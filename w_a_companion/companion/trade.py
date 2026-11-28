"""The Trading Board offer (P lines) and the Pokémon a trade brings back (M lines)."""
import os
import re
import time

from .pokemon import KANTO_DEX_COUNT, POKEMON_SIZE, Pokemon, national_dex, pk3_from_game
from . import pokedata as data

CHUNK_BYTES = 64
TYPE_MYSTERY = 9                            # ???
TRAINER_NAME_PATTERN = r"[A-Za-z0-9.\-!,]{1,7}"
RECEIVED_FOLDER = "received_pokemon"


def wanted_types():
    return [(i, name) for i, name in enumerate(data.TYPES) if i != TYPE_MYSTERY]


def trainer_problems(name, trainer_id, secret_id):
    found = []
    if not re.fullmatch(TRAINER_NAME_PATTERN, name):
        found.append("the station's name must be 1 to 7 letters or digits, no spaces")
    if not (0 <= trainer_id <= 0xFFFF and 0 <= secret_id <= 0xFFFF):
        found.append("the trainer ID and secret ID must be 0 to 65535")
    return found


def offer_notes(mon):
    """union_room.c GetUnionRoomTradeMessageId"""
    if national_dex(mon.species) > KANTO_DEX_COUNT:
        return ["only players with the National Dex can take a Pokémon from outside Kanto (#%d)" % national_dex(mon.species)]
    return []


def trainer_line(name, trainer_id, secret_id, gender):
    return "P trainer %s %d %d %d" % (name, trainer_id, secret_id, 1 if gender else 0)


def offer_lines(mon, wanted_type, trainer):
    """trainer is (name, trainer id, secret id, gender)."""
    raw = mon.encode()
    lines = [trainer_line(*trainer), "P begin %s %d %d %d" % (mon.board_name(), mon.species, mon.level, wanted_type)]
    for offset in range(0, POKEMON_SIZE, CHUNK_BYTES):
        lines.append("P mon %d %s" % (offset, raw[offset:offset + CHUNK_BYTES].hex()))
    lines.append("P commit")
    return lines


def received_pokemon(line):
    """(Pokemon, checksum_ok), or None if the line is cut short."""
    digits = line[2:].strip()
    if len(digits) != 2 * POKEMON_SIZE:
        return None
    return Pokemon.decode(bytes.fromhex(digits))


def save_received(raw, mon, folder=RECEIVED_FOLDER):
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, "%s %s.pk3" % (time.strftime("%Y%m%d-%H%M%S"), mon.board_name()))
    with open(path, "wb") as f:
        f.write(pk3_from_game(raw))
    return path
