#!/usr/bin/env python3
"""openvelo: write catalog.json, the list of downloadable maps the device reads. SPDX-License-Identifier: GPL-3.0-or-later

Usage: python3 -B -I tools/maps/catalog.py <maps-dir> <release-tag> <YYYY-MM-DD>
<maps-dir> mirrors openvelo/maps/ on the device. Writes <maps-dir>/catalog.json; downloads and uploads nothing.
Format: docs/architecture/map-distribution.md
"""
import datetime, hashlib, json, pathlib, re, sys

REPO = "https://github.com/FAKKIUZ/openvelo-maps/releases/download"
# countries small enough (under about 300 MB) to be one map: europe/<id>/<id>.map
COUNTRIES = {
    "albania": "Albania", "cyprus": "Cipro", "estonia": "Estonia", "kosovo": "Kosovo",
    "latvia": "Lettonia", "liechtenstein": "Liechtenstein", "malta": "Malta",
    "moldova": "Moldavia", "montenegro": "Montenegro", "north-macedonia": "Macedonia del Nord", "slovenia": "Slovenia",
}
KINDS = ("map", "ovroads", "ovtowns")   # the files of one area, all named after it
REGIONS = {
    "abruzzo": "Abruzzo", "basilicata": "Basilicata", "calabria": "Calabria", "campania": "Campania",
    "emilia-romagna": "Emilia-Romagna", "friuli-venezia-giulia": "Friuli-Venezia Giulia", "lazio": "Lazio",
    "liguria": "Liguria", "lombardia": "Lombardia", "marche": "Marche", "molise": "Molise", "piemonte": "Piemonte",
    "puglia": "Puglia", "sardegna": "Sardegna", "sicilia": "Sicilia", "toscana": "Toscana",
    "trentino-alto-adige": "Trentino-Alto Adige", "umbria": "Umbria", "valle-d-aosta": "Valle d'Aosta", "veneto": "Veneto",
}
SWISS = {"switzerland": "Switzerland"}
# countries published in regions: europe/<country>/<region>/<region>.map
# countries published as one area: europe/<id>/<id>/<id>.map (like Switzerland)
ONE_AREA = {
    "andorra": "Andorra", "ireland": "Irlanda",
    "austria": "Austria", "belgium": "Belgio", "czech-republic": "Cechia", "denmark": "Danimarca", 
    "luxembourg": "Lussemburgo", "netherlands": "Paesi Bassi", "portugal": "Portogallo",
    "slovakia": "Slovacchia", 
}
FRANCE = {
    "alsace": "Alsace", "aquitaine": "Aquitaine", "auvergne": "Auvergne", "basse-normandie": "Basse-Normandie",
    "bourgogne": "Bourgogne", "bretagne": "Bretagne", "centre": "Centre", "champagne-ardenne": "Champagne-Ardenne",
    "corse": "Corse", "franche-comte": "Franche-Comte", "haute-normandie": "Haute-Normandie", "ile-de-france": "Ile-de-France",
    "languedoc-roussillon": "Languedoc-Roussillon", "limousin": "Limousin", "lorraine": "Lorraine",
    "midi-pyrenees": "Midi-Pyrenees", "nord-pas-de-calais": "Nord-Pas-de-Calais", "pays-de-la-loire": "Pays de la Loire",
    "picardie": "Picardie", "poitou-charentes": "Poitou-Charentes",
    "provence-alpes-cote-d-azur": "Provence-Alpes-Cote d'Azur", "rhone-alpes": "Rhone-Alpes",
}
SPAIN = {
    "andalucia": "Andalucia", "aragon": "Aragon", "asturias": "Asturias", "cantabria": "Cantabria",
    "castilla-la-mancha": "Castilla-La Mancha", "castilla-y-leon": "Castilla y Leon", "catalunya": "Catalunya",
    "comunidad-de-madrid": "Comunidad de Madrid", "comunidad-foral-de-navarra": "Navarra",
    "comunitat-valenciana": "Comunitat Valenciana", "euskadi": "Euskadi", "extremadura": "Extremadura", "galicia": "Galicia",
    "illes-balears": "Illes Balears", "la-rioja": "La Rioja", "region-de-murcia": "Region de Murcia",
}
POLAND = {
    "dolnoslaskie": "Dolnoslaskie", "kujawsko-pomorskie": "Kujawsko-Pomorskie", "lodzkie": "Lodzkie", "lubelskie": "Lubelskie",
    "lubuskie": "Lubuskie", "malopolskie": "Malopolskie", "mazowieckie": "Mazowieckie", "opolskie": "Opolskie",
    "podkarpackie": "Podkarpackie", "podlaskie": "Podlaskie", "pomorskie": "Pomorskie", "slaskie": "Slaskie",
    "swietokrzyskie": "Swietokrzyskie", "warminsko-mazurskie": "Warminsko-Mazurskie", "wielkopolskie": "Wielkopolskie",
    "zachodniopomorskie": "Zachodniopomorskie",
}
TURKEY = {'turkey-west': 'Turkey West', 'turkey-center-west': 'Turkey Center-West', 'turkey-center': 'Turkey Center', 'turkey-center-east': 'Turkey Center-East', 'turkey-east': 'Turkey East'}
FINLAND = {'finland-south': 'Finland South', 'finland-center': 'Finland Center', 'finland-north': 'Finland North', 'finland-lapland-west': 'Lapland West', 'finland-lapland-east': 'Lapland East'}
SWEDEN = {'sweden-south': 'Sweden South', 'sweden-south-center': 'Sweden South-Center', 'sweden-center': 'Sweden Center', 'sweden-north-center': 'Sweden North-Center', 'sweden-north': 'Sweden North', 'sweden-far-north': 'Sweden Far North'}
NORWAY = {'norway-south': 'Norway South', 'norway-west': 'Norway West', 'norway-center': 'Norway Center', 'norway-helgeland': 'Helgeland', 'norway-lofoten': 'Lofoten', 'norway-troms': 'Troms', 'norway-finnmark': 'Finnmark'}
UNITED_KINGDOM = {'england-south': 'England South', 'wales-midlands': 'Wales and Midlands', 'england-north': 'England North', 'scotland-south': 'Scotland South', 'scotland-highlands': 'Scotland Highlands', 'scotland-north': 'Scotland North', 'northern-ireland': 'Northern Ireland'}
MALAYSIA = {"malaysia-peninsular": "Peninsular Malaysia", "malaysia-sarawak": "Sarawak", "malaysia-sabah": "Sabah"}
BRUNEI = {"brunei": "Brunei"}
PHILIPPINES = {
    "bangsamoro": "Bangsamoro", "bicol-region": "Bicol Region", "cagayan-valley": "Cagayan Valley", "calabarzon": "Calabarzon",
    "caraga": "Caraga", "central-luzon": "Central Luzon", "central-visayas": "Central Visayas", "cordillera": "Cordillera",
    "davao-region": "Davao Region", "eastern-visayas": "Eastern Visayas", "ilocos-region": "Ilocos Region",
    "metro-manila": "Metro Manila", "mimaropa": "Mimaropa", "negros-island-region": "Negros Island Region",
    "northern-mindanao": "Northern Mindanao", "soccsksargen": "Soccsksargen", "western-visayas": "Western Visayas",
    "zamboanga-peninsula": "Zamboanga Peninsula",
}
INDONESIA = {
    "aceh": "Aceh", "bali": "Bali", "bangka-belitung-islands": "Bangka Belitung Islands", "banten": "Banten",
    "bengkulu": "Bengkulu", "central-java": "Central Java", "central-kalimantan": "Central Kalimantan",
    "central-papua": "Central Papua", "central-sulawesi": "Central Sulawesi", "east-java": "East Java",
    "east-kalimantan": "East Kalimantan", "east-nusa-tenggara": "East Nusa Tenggara", "gorontalo": "Gorontalo",
    "highland-papua": "Highland Papua", "jakarta": "Jakarta", "jambi": "Jambi", "lampung": "Lampung",
    "maluku-central": "Maluku (central)", "maluku-east": "Maluku (east)", "maluku-west": "Maluku (west)",
    "north-kalimantan": "North Kalimantan", "north-maluku-east": "North Maluku (east)",
    "north-maluku-west": "North Maluku (west)", "north-sulawesi": "North Sulawesi", "north-sumatra": "North Sumatra",
    "papua-central": "Papua (central)", "papua-east": "Papua (east)", "papua-west": "Papua (west)", "riau": "Riau",
    "riau-islands-east": "Riau Islands (east)", "riau-islands-west": "Riau Islands (west)",
    "south-kalimantan": "South Kalimantan", "south-papua": "South Papua",
    "south-sulawesi-north": "South Sulawesi (north)", "south-sulawesi-south": "South Sulawesi (south)",
    "south-sumatra": "South Sumatra", "southeast-sulawesi": "Southeast Sulawesi", "southwest-papua": "Southwest Papua",
    "west-java": "West Java", "west-kalimantan-north": "West Kalimantan (north)",
    "west-kalimantan-south": "West Kalimantan (south)", "west-nusa-tenggara": "West Nusa Tenggara",
    "west-papua-east": "West Papua (east)", "west-papua-west": "West Papua (west)", "west-sulawesi": "West Sulawesi",
    "west-sumatra": "West Sumatra", "yogyakarta": "Yogyakarta",
}
GERMANY = {
    "germany-south-west": "Germania south west",
    "germany-south-center": "Germania south center",
    "germany-south-east": "Germania south east",
    "germany-mid-south-west": "Germania mid south west",
    "germany-mid-south-center": "Germania mid south center",
    "germany-mid-south-east": "Germania mid south east",
    "germany-mid-north-west": "Germania mid north west",
    "germany-mid-north-center": "Germania mid north center",
    "germany-mid-north-east": "Germania mid north east",
    "germany-north-west": "Germania north west",
    "germany-north-center": "Germania north center",
    "germany-north-east": "Germania north east",
}
BY_REGION = {"italy": REGIONS, "switzerland": SWISS, "france": FRANCE, "spain": SPAIN, "poland": POLAND,
             "malaysia": MALAYSIA, "brunei": BRUNEI, "philippines": PHILIPPINES, "indonesia": INDONESIA, "germany": GERMANY,
             "turkey": TURKEY, "finland": FINLAND, "sweden": SWEDEN, "norway": NORWAY, "united-kingdom": UNITED_KINGDOM,
             **{c: {c: n} for c, n in ONE_AREA.items()}}


def entry(path):
    if not path.is_file() or path.stat().st_size == 0:
        sys.exit(f"missing or empty: {path}")
    with path.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    return {"name": path.name, "size": path.stat().st_size, "sha256": digest}


def build(root, tag, date):
    if not re.fullmatch(r"[a-z0-9][a-z0-9.-]*", tag):
        sys.exit(f"bad tag: {tag}")
    datetime.date.fromisoformat(date)
    regions = []

    def area(d, name):
        rel = d.relative_to(root).as_posix()
        regions.append({"id": d.name, "name": name, "path": rel,
                        "files": [entry(d / f"{d.name}.{k}") for k in KINDS]})

    for continent in ("europe", "asia"):
        base = root / continent
        if not base.is_dir():
            continue
        for c in sorted(p for p in base.iterdir() if p.is_dir()):
            if continent == "europe" and c.name in COUNTRIES:
                area(c, COUNTRIES[c.name])
            elif c.name in BY_REGION:
                for d in sorted(p for p in c.iterdir() if p.is_dir()):
                    if d.name not in BY_REGION[c.name]:
                        sys.exit(f"unknown region folder: {d.name}")
                    area(d, BY_REGION[c.name][d.name])
            else:
                sys.exit(f"unknown country folder: {c.name}")
    if not regions:
        sys.exit("no region folders")
    return {"version": 1, "date": date, "base": f"{REPO}/{tag}/",
            "regions": regions}


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    root = pathlib.Path(sys.argv[1])
    text = json.dumps(build(root, sys.argv[2], sys.argv[3]), indent=1) + "\n"
    tmp = root / "catalog.json.part"
    tmp.write_text(text, encoding="utf-8")
    tmp.replace(root / "catalog.json")
    print(root / "catalog.json")
