"""struct Pokemon as FireRed stores it (pret include/pokemon.h), 100 bytes."""
import random
import re
import struct
from dataclasses import dataclass, field

from . import pokedata as data

POKEMON_SIZE = 100
BOX_POKEMON_SIZE = 80
MAX_LEVEL = 100
MAX_EV_TOTAL = 510
SHEDINJA, MEW, DEOXYS = 303, 151, 410
KANTO_DEX_COUNT = 151
MAIL_NONE = 0xFF
FIRST_MAIL_ITEM, LAST_MAIL_ITEM = 121, 132
LANGUAGE_ENGLISH = 2
VERSION_FIRE_RED = 4
METLOC_FATEFUL_ENCOUNTER = 255
BALLS = {1: "MASTER BALL", 2: "ULTRA BALL", 3: "GREAT BALL", 4: "POKé BALL", 5: "SAFARI BALL", 6: "NET BALL", 7: "DIVE BALL",
         8: "NEST BALL", 9: "REPEAT BALL", 10: "TIMER BALL", 11: "LUXURY BALL", 12: "PREMIER BALL"}
GAMES = {1: "SAPPHIRE", 2: "RUBY", 3: "EMERALD", 4: "FIRERED", 5: "LEAFGREEN", 15: "COLOSSEUM/XD"}
STAT_NAMES = ("HP", "ATTACK", "DEFENSE", "SPEED", "SP. ATK", "SP. DEF")

# GetSubstruct: where substructures 0 to 3 sit, for personality % 24
SUBSTRUCT_POSITIONS = [
    (0, 1, 2, 3), (0, 1, 3, 2), (0, 2, 1, 3), (0, 3, 1, 2), (0, 2, 3, 1), (0, 3, 2, 1),
    (1, 0, 2, 3), (1, 0, 3, 2), (2, 0, 1, 3), (3, 0, 1, 2), (2, 0, 3, 1), (3, 0, 2, 1),
    (1, 2, 0, 3), (1, 3, 0, 2), (2, 1, 0, 3), (3, 1, 0, 2), (2, 3, 0, 1), (3, 2, 0, 1),
    (1, 2, 3, 0), (1, 3, 2, 0), (2, 1, 3, 0), (3, 1, 2, 0), (2, 3, 1, 0), (3, 2, 1, 0)]

# sNatureStatTable
NATURE_EFFECTS = [
    (0, 0, 0, 0, 0), (1, -1, 0, 0, 0), (1, 0, -1, 0, 0), (1, 0, 0, -1, 0), (1, 0, 0, 0, -1),
    (-1, 1, 0, 0, 0), (0, 0, 0, 0, 0), (0, 1, -1, 0, 0), (0, 1, 0, -1, 0), (0, 1, 0, 0, -1),
    (-1, 0, 1, 0, 0), (0, -1, 1, 0, 0), (0, 0, 0, 0, 0), (0, 0, 1, -1, 0), (0, 0, 1, 0, -1),
    (-1, 0, 0, 1, 0), (0, -1, 0, 1, 0), (0, 0, -1, 1, 0), (0, 0, 0, 0, 0), (0, 0, 0, 1, -1),
    (-1, 0, 0, 0, 1), (0, -1, 0, 0, 1), (0, 0, -1, 0, 1), (0, 0, 0, -1, 1), (0, 0, 0, 0, 0)]

_CHARS = {" ": 0x00, "é": 0x1B, "&": 0x2D, "+": 0x2E, "=": 0x35, ";": 0x36, "%": 0x5B, "(": 0x5C, ")": 0x5D,
          "<": 0x85, ">": 0x86, "!": 0xAB, "?": 0xAC, ".": 0xAD, "-": 0xAE, "·": 0xAF, "…": 0xB0, "“": 0xB1,
          "”": 0xB2, "‘": 0xB3, "’": 0xB4, "'": 0xB4, "♂": 0xB5, "♀": 0xB6, "¥": 0xB7, ",": 0xB8, "×": 0xB9, "/": 0xBA,
          ":": 0xF0}
_CHARS.update({chr(ord("0") + i): 0xA1 + i for i in range(10)})
_CHARS.update({chr(ord("A") + i): 0xBB + i for i in range(26)})
_CHARS.update({chr(ord("a") + i): 0xD5 + i for i in range(26)})
_BYTES = {value: char for char, value in _CHARS.items() if char != "’"}
TEXT_CODES = {"{PLAYER}": b"\xFD\x01", "{STR_VAR_1}": b"\xFD\x02", "\n": b"\xFE", r"\p": b"\xFB", r"\l": b"\xFA"}


def encode_text(text, length=None):
    """With no length: the text and 0xFF. With one: cut to length, padded with 0xFF."""
    out = bytearray()
    i = 0
    while i < len(text):
        code = next((c for c in TEXT_CODES if text.startswith(c, i)), None)
        if code:
            out += TEXT_CODES[code]
            i += len(code)
        else:
            out.append(_CHARS.get(text[i], 0xAC))
            i += 1
    if length is None:
        return bytes(out) + b"\xFF"
    return bytes(out[:length].ljust(length, b"\xFF"))


def decode_text(raw):
    text = ""
    for b in raw:
        if b == 0xFF:
            break
        text += _BYTES.get(b, "?")
    return text


def can_encode(text):
    return all(c in _CHARS for c in text)


def is_species(species):
    return 0 < species < len(data.SPECIES) and data.SPECIES[species] is not None


def species_name(species):
    return data.SPECIES[species][0] if is_species(species) else "?"


def national_dex(species):
    return data.SPECIES[species][1]


def species_types(species):
    return data.SPECIES[species][3]


def gender_ratio(species):
    return data.SPECIES[species][4]


def has_two_genders(species):
    return gender_ratio(species) not in (0, 254, 255)


def has_two_abilities(species):
    return data.SPECIES[species][6][1] != 0


def ability_name(species, slot):
    return data.ABILITIES[data.SPECIES[species][6][1 if slot else 0]]


def item_name(item):
    return "NONE" if item == 0 else data.ITEMS[item] if item < len(data.ITEMS) else "?"


def move_name(move):
    return data.MOVES[move][0] if move < len(data.MOVES) else "?"


def met_location_name(location):
    if location == METLOC_FATEFUL_ENCOUNTER:
        return "FATEFUL ENCOUNTER"
    return data.MET_LOCATIONS.get(location, "LOCATION %d" % location)


def experience_for_level(species, level):
    n, growth = level, data.SPECIES[species][5]
    if n <= 1:
        return n
    cube = n * n * n
    if growth == 0:                         # medium fast
        return cube
    if growth == 1:                         # erratic
        if n <= 50: return (100 - n) * cube // 50
        if n <= 68: return (150 - n) * cube // 100
        if n <= 98: return ((1911 - 10 * n) // 3) * cube // 500
        return (160 - n) * cube // 100
    if growth == 2:                         # fluctuating
        if n <= 15: return ((n + 1) // 3 + 24) * cube // 50
        if n <= 36: return (n + 14) * cube // 50
        return ((n // 2) + 32) * cube // 50
    if growth == 3:                         # medium slow
        return 6 * cube // 5 - 15 * n * n + 100 * n - 140
    if growth == 4:                         # fast
        return 4 * cube // 5
    return 5 * cube // 4                    # slow


def level_from_experience(species, experience):
    level = 1
    while level <= MAX_LEVEL and experience_for_level(species, level) <= experience:
        level += 1
    return level - 1


def level_up_moves(species, level):
    """pokemon.c GiveBoxMonInitialMoveset"""
    moves = []
    for move_level, move in data.LEARNSETS.get(species, ()):
        if move_level > level:
            break
        if move in moves:
            continue
        if len(moves) == 4:
            moves.pop(0)
        moves.append(move)
    return moves


def pp_with_bonus(move, pp_bonuses, slot):
    base = data.MOVES[move][2] if move else 0
    return base + base * 20 * (pp_bonuses >> (2 * slot) & 3) // 100


def gender_from_personality(species, personality):
    ratio = gender_ratio(species)
    if ratio == 255:
        return "-"
    if ratio in (0, 254):
        return "M" if ratio == 0 else "F"
    return "F" if ratio > (personality & 0xFF) else "M"


def is_shiny(personality, trainer_id, secret_id):
    return (trainer_id ^ secret_id ^ (personality >> 16) ^ (personality & 0xFFFF)) < 8


def nature_modified(stat, nature, index):
    """pokemon.c ModifyStatByNature, u16 arithmetic included"""
    effect = NATURE_EFFECTS[nature][index - 1]
    if effect == 1:
        return ((stat * 110) & 0xFFFF) // 100
    if effect == -1:
        return ((stat * 90) & 0xFFFF) // 100
    return stat


def calculate_stats(species, level, ivs, evs, nature):
    """pokemon.c CalculateMonStats"""
    base = data.SPECIES[species][2]
    if species == SHEDINJA:
        hp = 1
    else:
        hp = ((2 * base[0] + ivs[0] + evs[0] // 4) * level) // 100 + level + 10
    stats = [hp]
    for index in range(1, 6):
        n = ((2 * base[index] + ivs[index] + evs[index] // 4) * level) // 100 + 5
        stats.append(nature_modified(n, nature, index))
    return stats


def secure_in_order(raw):
    """Tries the game's layout (shuffled, XORed) first, then PKHeX's .pk3 layout."""
    personality, ot_id = struct.unpack("<II", raw[:8])
    stored_checksum = struct.unpack("<H", raw[28:30])[0]
    key = personality ^ ot_id
    decrypted = b"".join(struct.pack("<I", word ^ key) for word in struct.unpack("<12I", raw[32:80]))
    positions = SUBSTRUCT_POSITIONS[personality % 24]
    as_game = b"".join(decrypted[positions[kind] * 12:positions[kind] * 12 + 12] for kind in range(4))
    for candidate in (as_game, bytes(raw[32:80])):
        if sum(struct.unpack("<24H", candidate)) & 0xFFFF == stored_checksum:
            return candidate, True
    return as_game, False


def pk3_from_game(raw):
    return bytes(raw[:32]) + secure_in_order(raw)[0] + bytes(raw[80:])


@dataclass
class Pokemon:
    species: int = 25
    level: int = 5
    nickname: str = ""
    held_item: int = 0
    moves: list = field(default_factory=list)
    personality: int = 0
    trainer_id: int = 4660
    secret_id: int = 22136
    ot_name: str = "STATION"
    ot_gender: int = 0
    ivs: list = field(default_factory=lambda: [31] * 6)      # HP, Atk, Def, Spe, SpA, SpD
    evs: list = field(default_factory=lambda: [0] * 6)
    ability_slot: int = 0
    friendship: int = -1                    # -1: species default
    ball: int = 4
    met_location: int = METLOC_FATEFUL_ENCOUNTER
    met_level: int = -1                     # -1: the level
    met_game: int = VERSION_FIRE_RED
    language: int = LANGUAGE_ENGLISH
    fateful: bool = False
    pp_bonuses: int = 0
    pokerus: int = 0
    markings: int = 0
    experience: int = -1                    # -1: least for the level
    contest: list = field(default_factory=lambda: [0] * 6)
    ribbons: int = 0
    is_egg: bool = False
    status: int = 0
    current_hp: int = -1                    # -1: full

    @property
    def nature(self):
        return self.personality % 25

    @property
    def gender(self):
        return gender_from_personality(self.species, self.personality)

    @property
    def shiny(self):
        return is_shiny(self.personality, self.trainer_id, self.secret_id)

    def personality_gives(self, nature, gender, shiny, ability_slot):
        return (self.nature == nature and self.shiny == shiny
                and (not has_two_genders(self.species) or self.gender == gender)
                and (not has_two_abilities(self.species) or self.personality & 1 == ability_slot))

    def set_personality(self, nature, gender=None, shiny=False, ability_slot=0, rng=None):
        """gender is ignored for a single-gender species. Ability slot is personality & 1."""
        rng = rng or random.Random()
        want_gender = gender if has_two_genders(self.species) else None
        want_slot = ability_slot if has_two_abilities(self.species) else None
        for _ in range(1_000_000):
            low = rng.getrandbits(16)
            if shiny:
                high = low ^ self.trainer_id ^ self.secret_id ^ rng.getrandbits(3)
            else:
                high = rng.getrandbits(16)
            personality = high << 16 | low
            if is_shiny(personality, self.trainer_id, self.secret_id) != shiny or personality % 25 != nature:
                continue
            if want_gender and gender_from_personality(self.species, personality) != want_gender:
                continue
            if want_slot is not None and personality & 1 != want_slot:
                continue
            self.personality = personality
            self.ability_slot = personality & 1 if want_slot is not None else 0
            return personality
        raise ValueError("no personality gives that")

    def final_moves(self):
        moves = [m for m in self.moves if m][:4] or level_up_moves(self.species, self.level)
        return moves + [0] * (4 - len(moves))

    def stats(self):
        return calculate_stats(self.species, self.level, self.ivs, self.evs, self.nature)

    def total_experience(self):
        low = experience_for_level(self.species, self.level)
        high = experience_for_level(self.species, self.level + 1) if self.level < MAX_LEVEL else low + 1
        return self.experience if low <= self.experience < high else low

    def display_name(self):
        return self.nickname or species_name(self.species)

    def board_name(self):
        name = species_name(self.species).replace("♂", "-M").replace("♀", "-F")
        name = re.sub(r"[^A-Z0-9.]+", "-", name).strip("-")
        return (name[:10] + "-L%d" % self.level)[:15]

    def problems(self, for_trade=True):
        found = []
        if not is_species(self.species):
            return ["pick a species"]
        if not 1 <= self.level <= MAX_LEVEL:
            found.append("the level must be 1 to 100")
        if FIRST_MAIL_ITEM <= self.held_item <= LAST_MAIL_ITEM:
            found.append("a mail item needs a letter the station can't write: pick another item")
        chosen = [m for m in self.moves if m]
        if len(set(chosen)) != len(chosen):
            found.append("a move is picked twice")
        if not for_trade:
            return found
        if sum(self.evs) > MAX_EV_TOTAL:
            found.append("the EVs add up to more than 510")
        if any(not 0 <= e <= 255 for e in self.evs):
            found.append("each EV must be 0 to 255")
        if any(not 0 <= iv <= 31 for iv in self.ivs):
            found.append("each IV must be 0 to 31")
        if len(self.nickname) > 10:
            found.append("the nickname is longer than 10 characters")
        if not 1 <= len(self.ot_name) <= 7:
            found.append("the OT name must be 1 to 7 characters")
        if not can_encode(self.nickname + self.ot_name):
            found.append("a name uses a character FireRed doesn't have")
        if self.species in (MEW, DEOXYS) and not self.fateful:
            found.append("Mew and Deoxys need the fateful encounter bit")
        return found

    def substructures(self):
        moves = self.final_moves()
        pp = [pp_with_bonus(move, self.pp_bonuses, slot) for slot, move in enumerate(moves)]
        friendship = data.SPECIES[self.species][7] if self.friendship < 0 else self.friendship
        growth = struct.pack("<HHIBBH", self.species, self.held_item, self.total_experience(), self.pp_bonuses, friendship, 0)
        attacks = struct.pack("<4H4B", *moves, *pp)
        condition = bytes(self.evs) + bytes(self.contest)
        met_level = self.level if self.met_level < 0 else self.met_level
        origins = (met_level & 0x7F) | (self.met_game & 0xF) << 7 | (self.ball & 0xF) << 11 | (self.ot_gender & 1) << 15
        iv_word = 0
        for i, iv in enumerate(self.ivs):
            iv_word |= (iv & 31) << (5 * i)
        ability_bit = self.ability_slot & 1 if has_two_abilities(self.species) else 0
        iv_word |= int(self.is_egg) << 30 | ability_bit << 31
        ribbons = (self.ribbons & 0x7FFFFFFF) | int(self.fateful) << 31
        misc = struct.pack("<BBHII", self.pokerus, self.met_location, origins, iv_word, ribbons)
        return [growth, attacks, condition, misc]

    def encode(self, encrypted=True):
        """encrypted=False gives PKHeX's .pk3 layout."""
        subs = self.substructures()
        checksum = sum(struct.unpack("<24H", b"".join(subs))) & 0xFFFF
        if encrypted:
            shuffled = [b""] * 4
            for kind, position in enumerate(SUBSTRUCT_POSITIONS[self.personality % 24]):
                shuffled[position] = subs[kind]
            key = self.personality ^ (self.trainer_id | self.secret_id << 16)
            secure = b"".join(struct.pack("<I", word ^ key) for word in struct.unpack("<12I", b"".join(shuffled)))
        else:
            secure = b"".join(subs)
        flags = 0x02 | int(self.is_egg) << 2
        box = struct.pack("<II", self.personality, self.trainer_id | self.secret_id << 16)
        box += encode_text(self.display_name(), 10) + bytes([self.language, flags]) + encode_text(self.ot_name, 7)
        box += bytes([self.markings]) + struct.pack("<HH", checksum, 0) + secure
        stats = self.stats()
        hp = stats[0] if self.current_hp < 0 else min(self.current_hp, stats[0])
        party = struct.pack("<IBBHHHHHHH", self.status, self.level, MAIL_NONE, hp, *stats)
        return box + party

    @classmethod
    def decode(cls, raw):
        """Takes 100 or 80 bytes, from the game or a .pk3. Returns (pokemon, checksum_ok)."""
        raw = bytes(raw)
        plain, checksum_ok = secure_in_order(raw)
        personality, ot_id = struct.unpack("<II", raw[:8])
        species, item, experience, pp_bonuses, friendship, _ = struct.unpack("<HHIBBH", plain[0:12])
        values = struct.unpack("<4H4B", plain[12:24])
        pokerus, met_location, origins, iv_word, ribbons = struct.unpack("<BBHII", plain[36:48])
        mon = cls(species=species, held_item=item, personality=personality, trainer_id=ot_id & 0xFFFF, secret_id=ot_id >> 16)
        mon.experience, mon.pp_bonuses, mon.friendship = experience, pp_bonuses, friendship
        mon.moves = [m for m in values[:4] if m]
        mon.evs, mon.contest = list(plain[24:30]), list(plain[30:36])
        mon.pokerus, mon.met_location = pokerus, met_location
        mon.met_level, mon.met_game, mon.ball, mon.ot_gender = origins & 0x7F, origins >> 7 & 0xF, origins >> 11 & 0xF, origins >> 15
        mon.ivs = [iv_word >> (5 * i) & 31 for i in range(6)]
        mon.is_egg, mon.ability_slot = bool(iv_word >> 30 & 1), iv_word >> 31
        mon.ribbons, mon.fateful = ribbons & 0x7FFFFFFF, bool(ribbons >> 31)
        nickname = decode_text(raw[8:18])
        mon.nickname = "" if nickname == species_name(species) else nickname
        mon.language, mon.ot_name, mon.markings = raw[18], decode_text(raw[20:27]), raw[27]
        if len(raw) >= POKEMON_SIZE and raw[84]:
            mon.status, mon.level = struct.unpack("<I", raw[80:84])[0], raw[84]
            mon.current_hp = struct.unpack("<H", raw[86:88])[0]
        elif is_species(species):
            mon.level = level_from_experience(species, experience)
        return mon, checksum_ok

    def summary(self):
        if not is_species(self.species):
            return "species %d (not a FireRed species)" % self.species
        name = self.display_name() + (" (%s)" % species_name(self.species) if self.nickname else "")
        gender = {"M": " ♂", "F": " ♀"}.get(self.gender, "")
        return "%s%s Lv.%d %s%s" % (name, gender, self.level, data.NATURES[self.nature], " ★" if self.shiny else "")
