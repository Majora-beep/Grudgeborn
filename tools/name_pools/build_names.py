"""Assemble data/names.json from tools/name_pools/*.txt (python -I tools/name_pools/build_names.py .): dedupe, drop vanilla NPC names and famous names, report counts."""
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = Path(sys.argv[1])
VANILLA_WORDS = {w.strip().lower() for w in (REPO / "tests" / "vanilla_npc_names.txt").read_text().splitlines()
                 if w.strip() and not w.startswith("#")}
# Optional: full names (tools/list_npc_names.py without --words) saved next to this script; the words file covers the rest.
_full = HERE / "vanilla_full.txt"
VANILLA_FULL = {w.strip().lower() for w in _full.read_text().splitlines() if w.strip()} if _full.exists() else set()

# Real-world famous people, myth and fiction, and Elder Scrolls lore figures a stranger should not share a name with.
FAMOUS = {w.lower() for w in """
Ragnar Odin Thor Loki Freya Freyja Frigg Baldur Balder Beowulf Harald Canute Cnut Rollo Leif Leifr Sigurd Grettir Njal Egil Ivar
Ubbe Halfdan Sweyn Brunhild Brynhild Brynhildr Gudrun Siegfried Aslaug Lagertha Embla Eir Idunn Skadi Lofn Tyr Heimdall Hel Fenrir
Hrothgar Hrolf Karlsefni Snorri Kveldulf Freydis Yrsa Erik Eirik Valkyrie Mjolnir
Julius Caesar Augustus Nero Caligula Tiberius Hadrian Trajan Brutus Cicero Spartacus Cassius Antonius Octavian Octavius Pompey
Pompeius Claudius Vespasian Domitian Commodus Seneca Ovid Virgil Horace Livy Pliny Cato Sulla Marius Crassus Agrippa Drusus Nerva
Petronius Suetonius Tacitus Tarquin Lucretius Lucretia Messalina Calpurnia Agrippina Cleopatra Dolabella Sertorius Trebonius Cinna
Merlin Arthur Lancelot Guinevere Gawain Percival Tristan Isolde Iseult Morgana Galahad Mordred Rhiannon Ceridwen Branwen Niamh Deirdre
Napoleon Joan Charlemagne Clovis Roland Heloise Rousseau Rabelais Perrault Champlain Duchamp Escoffier Massenet Montfort Navarre
Juliette Romeo Cosette
Aragorn Legolas Galadriel Elrond Elendil Celeborn Thranduil Arwen Eowyn Faramir Boromir Gimli Frodo Earendil Feanor Fingolfin Finrod
Luthien Beren Glorfindel Celebrimbor Haldir Elrohir Elladan Thingol Turgon Idril Nimrodel Amroth Aegnor Angrod Finarfin Galdor
Gwindor Ecthelion Cirdan Tuor Turin Hurin Maedhros Maglor Elwing Isildur Anarion Denethor Gildor Maeglin Inglor Lindir Gorbag
Shagrat Grishnakh Ugluk Uglak Lugdush Mauhur Snaga Azog Bolg Gothmog Radbug Muzgash Lagduf Ufthak Shelob Amarie Anaire Earwen
Aerith Baelor Khazad Valar
Muhammad Saladin Harun Sinbad Aladdin Scheherazade Jasmine Jafar Fatima Aisha Khadija Maryam Musa Isa Ibrahim Yusuf Daoud Rustam
Sohrab Jamshed Jamshid Tafari Kofi Kwame Gamal Bashar Benazir Hafiz Mahdi Umar Ali Amun Ormazd Okonkwo Moussa Abbas Kadija
Tiber Septim Talos Ysgramor Wulfharth Jurgen Reman Pelinal Alessia Morihaus Nerevar Vivec Almalexia Sotha Dagoth Azura Vehk
Indoril Mannimarco Barenziah Tharn Uriel Martin Ocato Lucien Mehrunes Hermaeus Sheogorath Kagrenac Dumac Gortwog Emeric Ayrenn
Naemon Abnur Cadwell Varen Razum-dar Lyris Euraxia Cosades Pelagius Nominoe Divayth Gothren Venim Voryn Velothi Sadrith Redoran
Telvanni Hlaalu Dres Direnni Ascendant Kodlak Ulfric Tullius
""".split()}

ASCII = re.compile(r"^[A-Za-z' -]+$")


def parse(path):
    sections, cur = {}, None
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("## "):
            cur = line[3:].strip()
            sections[cur] = []
            continue
        if cur is None:
            continue
        if cur == "patronymic":
            if ":" in line:
                k, v = line.split(":", 1)
                sections[cur].append((k.strip(), v.strip()))
            continue
        for item in line.split(","):
            item = item.strip()
            if item and "?" not in item:
                sections[cur].append(item)
    return sections


report = []


def dedupe(items, what):
    seen, out = set(), []
    for i in items:
        if i.lower() in seen:
            report.append(f"dup {what}: {i}")
            continue
        seen.add(i.lower())
        out.append(i)
    return out


def name_words(n):
    return [w for w in n.split(" ") if w and w[0].isupper()]


def clean_names(items, what):
    out = []
    for n in dedupe(items, what):
        if not ASCII.match(n):
            report.append(f"non-ascii {what}: {n}")
            continue
        words = name_words(n) + [n]
        parts = set()
        for w in words:
            parts.add(w.lower())
            parts.update(p.lower() for p in w.split("-") if len(p) > 3)
        if any(w.lower() in VANILLA_WORDS for w in words) or n.lower() in VANILLA_FULL:
            report.append(f"vanilla {what}: {n}")
            continue
        if parts & FAMOUS:
            report.append(f"famous {what}: {n}")
            continue
        out.append(n)
    return out


def clean_epithets(items, what):
    out = []
    for e in dedupe(items, what):
        if not ASCII.match(e):
            report.append(f"non-ascii {what}: {e}")
            continue
        single = " " not in e
        if e.lower() in VANILLA_FULL or (single and e.lower() in VANILLA_WORDS):
            report.append(f"vanilla {what}: {e}")
            continue
        out.append(e)
    return out


def main():
    pools = {p.stem: parse(p) for p in sorted(HERE.glob("*.txt"))}
    old = json.loads(re.sub(r"^\s*//.*$", "", (REPO / "data" / "names.json").read_text(), flags=re.M)) if (REPO / "data" / "names.json").exists() else {}
    races = ["Nord", "Imperial", "Breton", "Redguard", "Dunmer", "Altmer", "Bosmer", "Orsimer", "Khajiit", "Argonian"]
    chances = {  # surnameChance, epithetChance
        "Nord": (1.0, 0.15), "Imperial": (0.9, 0.12), "Breton": (0.85, 0.12), "Redguard": (0.4, 0.12), "Dunmer": (0.8, 0.12),
        "Altmer": (0.35, 0.12), "Bosmer": (0.3, 0.12), "Orsimer": (1.0, 0.12), "Khajiit": (0.0, 0.25), "Argonian": (0.0, 0.25),
    }
    out = {}
    c = pools["Common"]
    common = {"epithets": clean_epithets(c["epithets"], "Common.epithets"), "temper": {}, "injuries": {}}
    for k, v in c.items():
        if k.startswith("temper."):
            common["temper"][k[7:]] = clean_epithets(v, k)
        elif k.startswith("injuries."):
            common["injuries"][k[9:]] = clean_epithets(v, k)
    out["Common"] = common
    for r in races:
        s = pools[r]
        e = {}
        e["male"] = clean_names(s["male"], f"{r}.male")
        e["female"] = clean_names(s["female"], f"{r}.female")
        both = {n.lower() for n in e["male"]} & {n.lower() for n in e["female"]}
        if both:
            report.append(f"{r}: in both male and female, kept as male: {sorted(both)}")
            e["female"] = [n for n in e["female"] if n.lower() not in both]
        if "surnames" in s:
            e["surnames"] = clean_names(s["surnames"], f"{r}.surnames")
        e["epithets"] = clean_epithets(s["epithets"], f"{r}.epithets")
        sc, ec = chances[r]
        if "surnames" in e:
            e["surnameChance"] = sc
        e["epithetChance"] = ec
        if "patronymic" in s:
            pat = dict(s["patronymic"])
            e["patronymic"] = {"chance": 0.5, "male": pat["male"], "female": pat["female"]}
        if r == "Orsimer":
            e["patronymic"] = {"chance": 0.5, "male": "gro-{f}", "female": "gra-{f}"}
            e["surnameFormat"] = {"male": "gro-{s}", "female": "gra-{s}"}
        if r == "Khajiit":
            prefixes = {k[9:]: s[k] for k in s if k.startswith("prefixes.")}
            allp = sorted({p for v in prefixes.values() for p in v})
            stems = {}
            for sex in ("male", "female"):
                kept = []
                for st in dedupe(s[f"stems.{sex}"], f"Khajiit.stems.{sex}"):
                    forms = [p + st for p in allp] + [st.capitalize()]
                    forms += [f + x for f in forms for x in s["suffixes"]]
                    hit = [f for f in forms if f.lower() in VANILLA_WORDS or f.lower() in VANILLA_FULL]
                    if hit:
                        report.append(f"vanilla Khajiit stem {st}: {hit}")
                        continue
                    if not re.match(r"^[a-z]+$", st):
                        report.append(f"bad stem {st}")
                        continue
                    kept.append(st)
                stems[sex] = kept
            both = set(stems["male"]) & set(stems["female"])
            stems["female"] = [x for x in stems["female"] if x not in both]
            e["stems"] = stems
            e["prefixes"] = prefixes
            e["prefixChance"] = 0.5
            e["suffixes"] = s["suffixes"]
            e["suffixChance"] = 0.1
        if r == "Argonian":
            deeds = {k[6:]: dedupe(s[k], k) for k in s if k.startswith("deeds.")}
            for verbs, tails in (("go", "where"), ("do", "what")):
                for v in deeds[verbs]:
                    for t in deeds[tails]:
                        n = f"{v}-{t}"
                        if n.lower() in VANILLA_WORDS or n.lower() in VANILLA_FULL:
                            report.append(f"vanilla deed name {n}")
            e["deeds"] = deeds
            e["deedChance"] = 0.55
        out[r] = e

    # counts
    print(f"{'race':10} {'male':>12} {'female':>12} {'surnames':>12} {'epithets':>12}  extra")
    for r in races:
        o, n = old.get(r, {}), out[r]
        def cnt(k):
            return f"{len(o.get(k, []))}->{len(n.get(k, []))}"
        extra = ""
        if r == "Khajiit":
            extra = f"stems {len(n['stems']['male'])}m/{len(n['stems']['female'])}f"
        if r == "Argonian":
            d = n["deeds"]
            extra = f"deed names {len(d['go']) * len(d['where']) + len(d['do']) * len(d['what'])} (was 324)"
        print(f"{r:10} {cnt('male'):>12} {cnt('female'):>12} {cnt('surnames'):>12} {cnt('epithets'):>12}  {extra}")
    print(f"Common epithets {len(common['epithets'])}, temper {sum(len(v) for v in common['temper'].values())}, "
          f"injury variants {sum(len(v) for v in common['injuries'].values())}")
    for line in report:
        print("  " + line)

    (REPO / "data" / "names.json").write_text(render(out), encoding="utf-8", newline="\n")


def jlist(items, indent, width=128):
    if not items:
        return "[]"
    lines, cur = [], ""
    for i in items:
        tok = json.dumps(i) + ", "
        if len(cur) + len(tok) + indent > width and cur:
            lines.append(cur.rstrip())
            cur = ""
        cur += tok
    lines.append(cur.rstrip().rstrip(","))
    pad = " " * indent
    return "[\n" + "\n".join(pad + l for l in lines) + "\n" + " " * (indent - 2) + "]"


def render(out):
    head = """{
  // Name pools (core/src/names.cpp; docs/DESIGN.md "Names"). Written for Grudgeborn; checked by sim_test against every
  // NPC name in Skyrim's masters (tests/vanilla_npc_names.txt, from tools/list_npc_names.py) so no stranger is "Ulfric".
  //   male / female: first names. surnames: family or clan names, used with surnameChance unless a patronymic is rolled.
  //   patronymic: {f} is the father's name ("Hakon-Son", "gro-Burzog"). surnameFormat: {s} is the surname ("gra-Bagol").
  //   epithets: this race's own; "Common" adds deed epithets for everyone, temper epithets (by Temper) and the mercy
  //   code's injury epithets ("injuries", variants of rules::kInjuryEpithet, kept in injury order).
  //   Khajiit: a prefix by rank (common / officer / leader) on a lower-case stem ("Ri'zahjar"), sometimes a suffix ("-dar").
  //   Argonian: Jel names, or with deedChance a deed-name: deeds.go + deeds.where ("Wades-In-Reeds") or deeds.do +
  //   deeds.what ("Counts-Every-Debt").
"""
    parts = []
    for key, val in out.items():
        fields = []
        for k, v in val.items():
            if isinstance(v, list):
                fields.append(f'    "{k}": {jlist(v, 6)}')
            elif isinstance(v, dict):
                sub = []
                for k2, v2 in v.items():
                    if isinstance(v2, list):
                        sub.append(f'      "{k2}": {jlist(v2, 8)}')
                    else:
                        sub.append(f'      "{k2}": {json.dumps(v2)}')
                fields.append(f'    "{k}": {{\n' + ",\n".join(sub) + "\n    }")
            else:
                fields.append(f'    "{k}": {json.dumps(v)}')
        parts.append(f'  "{key}": {{\n' + ",\n".join(fields) + "\n  }")
    return head + ",\n".join(parts) + "\n}\n"


if __name__ == "__main__":
    main()
