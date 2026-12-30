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
CANADA_EAST = {
    "new-brunswick-arhaio": "New Brunswick 46.4N 66.2W",
    "newfoundland-and-labrador-arlajh": "Newfoundland and Labrador 48.4N 56.0W",
    "newfoundland-and-labrador-arsajh": "Newfoundland and Labrador 52.1N 57.2W",
    "nova-scotia-arfait": "Nova Scotia 45.4N 62.9W",
    "ontario-arbahm": "Ontario 43.1N 81.2W",
    "ontario-ardaht": "Ontario 45.1N 76.9W",
    "ontario-arhahi": "Ontario 46.0N 82.1W",
    "ontario-armahh": "Ontario 48.9N 82.2W",
    "ontario-arnagx": "Ontario 49.1N 87.5W",
    "ontario-aroagn": "Ontario 49.2N 92.6W",
    "ontario-artagn": "Ontario 51.9N 92.6W",
    "ontario-artagx": "Ontario 51.9N 88.0W",
    "ontario-artahi": "Ontario 51.9N 82.1W",
    "prince-edward-island-arkaix": "Prince Edward Island 47.0N 62.9W",
    "quebec-ariaht": "Quebec 47.2N 76.8W",
    "quebec-ariaid": "Quebec 46.1N 71.9W",
    "quebec-armaid": "Quebec 48.4N 71.2W",
    "quebec-armaio": "Quebec 48.8N 65.6W",
    "quebec-armajb": "Quebec 49.5N 59.8W",
    "quebec-arqaht": "Quebec 50.4N 76.6W",
    "quebec-arqaie": "Quebec 51.6N 71.1W",
    "quebec-arsaio": "Quebec 51.6N 65.6W",
    "quebec-arvahu": "Quebec 53.0N 76.8W",
}
CANADA_WEST = {
    "alberta-arqaez": "Alberta 50.4N 112.5W",
    "alberta-artaeq": "Alberta 52.6N 117.5W",
    "alberta-arvaez": "Alberta 53.1N 112.5W",
    "alberta-asaaeq": "Alberta 55.8N 117.5W",
    "alberta-asaafa": "Alberta 55.8N 112.5W",
    "alberta-ashaer": "Alberta 58.9N 114.9W",
    "british-columbia-aroaec": "British Columbia 49.6N 125.2W",
    "british-columbia-aroaej": "British Columbia 49.6N 121.8W",
    "british-columbia-arqaea": "British Columbia 50.6N 127.0W",
    "british-columbia-arqaep": "British Columbia 50.2N 117.1W",
    "british-columbia-aruaec": "British Columbia 52.5N 123.4W",
    "british-columbia-arvaep": "British Columbia 52.8N 118.1W",
    "british-columbia-arwadq": "British Columbia 53.4N 129.5W",
    "british-columbia-arzaed": "British Columbia 55.4N 123.1W",
    "british-columbia-asaads": "British Columbia 55.9N 128.9W",
    "british-columbia-asgaed": "British Columbia 58.5N 123.6W",
    "british-columbia-ashadr": "British Columbia 58.9N 129.1W",
    "british-columbia-asiadg": "British Columbia 59.2N 135.0W",
    "manitoba-arqaga": "Manitoba 51.0N 98.4W",
    "manitoba-arxaga": "Manitoba 55.0N 100.6W",
    "manitoba-arxagb": "Manitoba 55.0N 97.4W",
    "manitoba-arxagm": "Manitoba 53.8N 94.6W",
    "manitoba-ascagl": "Manitoba 56.1N 93.0W",
    "northwest-territories-asmaej": "Northwest Territories 61.9N 121.1W",
    "northwest-territories-asmaer": "Northwest Territories 61.2N 115.0W",
    "northwest-territories-asraer": "Northwest Territories 63.6N 114.9W",
    "northwest-territories-aswaec": "Northwest Territories 66.1N 122.8W",
    "northwest-territories-asyadl": "Northwest Territories 68.0N 132.0W",
    "saskatchewan-arqafk": "Saskatchewan 51.0N 107.8W",
    "saskatchewan-arqaft": "Saskatchewan 51.0N 103.4W",
    "saskatchewan-arxafk": "Saskatchewan 55.0N 107.9W",
    "saskatchewan-arxafs": "Saskatchewan 55.0N 103.6W",
    "yukon-asmada": "Yukon 61.5N 137.8W",
    "yukon-asmadn": "Yukon 61.2N 131.1W",
    "yukon-asrada": "Yukon 64.4N 138.6W",
    "yukon-assadk": "Yukon 63.6N 133.5W",
}
MEXICO = {
    "aguascalientes-apnafy": "Aguascalientes 22.2N 102.1W",
    "baja-california-aqaaet": "Baja California 29.2N 115.4W",
    "baja-california-aqfaew": "Baja California 31.8N 115.8W",
    "baja-california-sur-apqaff": "Baja California Sur 25.4N 110.8W",
    "baja-california-sur-apwaez": "Baja California Sur 27.2N 113.8W",
    "campeche-apfagt": "Campeche 19.4N 90.6W",
    "chiapas-aozagp": "Chiapas 16.4N 92.2W",
    "chihuahua-apvafm": "Chihuahua 27.1N 106.2W",
    "chihuahua-aqbafm": "Chihuahua 30.4N 106.0W",
    "coahuila-aptafw": "Coahuila 27.2N 101.8W",
    "colima-aphafi": "Colima 19.2N 107.1W",
    "durango-appafp": "Durango 24.8N 104.8W",
    "guanajuato-apkaga": "Guanajuato 21.0N 100.8W",
    "guerrero-apcafz": "Guerrero 17.8N 100.0W",
    "hidalgo-apjage": "Hidalgo 20.6N 98.8W",
    "jalisco-apiafs": "Jalisco 21.0N 103.5W",
    "mexico-city-apiagf": "Mexico City 19.4N 99.0W",
    "michoacan-apgafw": "Michoacan 19.4N 101.8W",
    "morelos-apgagf": "Morelos 18.8N 99.0W",
    "nayarit-aplafq": "Nayarit 21.9N 105.1W",
    "nuevo-leon-apqagb": "Nuevo Leon 25.6N 99.8W",
    "oaxaca-apbagh": "Oaxaca 17.4N 96.1W",
    "puebla-apfagg": "Puebla 19.4N 97.8W",
    "queretaro-apkagd": "Queretaro 21.0N 99.6W",
    "quintana-roo-apgagz": "Quintana Roo 19.9N 87.9W",
    "san-luis-potosi-apmafz": "San Luis Potosi 23.0N 100.1W",
    "sinaloa-appafl": "Sinaloa 24.9N 107.4W",
    "sonora-apwaff": "Sonora 27.9N 110.4W",
    "sonora-aqdafa": "Sonora 31.1N 111.6W",
    "state-of-mexico-apgagd": "State of Mexico 19.4N 99.4W",
    "tabasco-apeagp": "Tabasco 18.1N 92.5W",
    "tamaulipas-apoage": "Tamaulipas 25.1N 98.5W",
    "tlaxcala-apiagg": "Tlaxcala 19.5N 98.1W",
    "veracruz-apeagj": "Veracruz 18.6N 95.5W",
    "veracruz-apkagg": "Veracruz 21.4N 97.5W",
    "yucatan-apjagx": "Yucatan 20.8N 88.9W",
    "zacatecas-apmafv": "Zacatecas 23.1N 102.4W",
}
US_WEST = {
    "area-jtkpz": "West 33.8N 109.6W",
    "area-juans": "West 34.0N 113.9W",
    "area-juarb": "West 34.0N 105.2W",
    "area-kdqxb": "West 38.8N 109.6W",
    "area-kdqyu": "West 38.8N 105.2W",
    "area-kdwci": "West 38.8N 118.0W",
    "area-kdwdx": "West 38.8N 113.9W",
    "area-kmrcx": "West 43.2N 116.1W",
    "area-kmref": "West 43.2N 112.6W",
    "area-kmrfn": "West 43.2N 109.2W",
    "area-kmrgw": "West 43.2N 105.8W",
    "area-kmwka": "West 43.2N 119.5W",
    "area-knmic": "West 43.6N 122.9W",
    "area-kuqsg": "West 47.1N 123.0W",
    "area-kuqto": "West 47.1N 119.5W",
    "area-kuqux": "West 47.1N 116.1W",
    "area-kuqwf": "West 47.1N 112.6W",
    "area-kuqxo": "West 47.1N 109.2W",
    "area-kuqyw": "West 47.1N 105.8W",
    "california-jvgls": "California 34.7N 116.0W",
    "california-jvrbd": "California 34.9N 119.9W",
    "california-kfbzd": "California 39.5N 123.1W",
    "california-kfcam": "California 39.5N 119.5W",
    "colorado-kegxi": "Colorado 39.0N 107.3W",
    "colorado-kegyr": "Colorado 39.0N 103.8W",
}
US_MIDWEST = {
    "area-kbvew": "Midwest 37.8N 94.1W",
    "area-kcqoz": "Midwest 38.2N 88.3W",
    "area-kewyr": "Midwest 39.4N 102.3W",
    "area-kewzy": "Midwest 39.4N 99.0W",
    "area-kexga": "Midwest 39.4N 83.1W",
    "area-khdqw": "Midwest 40.5N 94.1W",
    "area-kiukv": "Midwest 41.2N 83.1W",
    "area-klggj": "Midwest 42.4N 88.3W",
    "area-knmqq": "Midwest 43.6N 100.8W",
    "area-knsbq": "Midwest 43.7N 94.1W",
    "area-ktapr": "Midwest 46.3N 88.8W",
    "area-kvbrs": "Midwest 47.2N 100.7W",
    "area-kvmle": "Midwest 47.5N 94.1W",
    "illinois-kfslk": "Illinois 39.8N 89.5W",
    "michigan-kmwxh": "Michigan 43.2N 85.0W",
    "michigan-ktfyx": "Michigan 46.4N 86.8W",
}
US_NORTHEAST = {
    "area-khdxw": "Northeast 40.5N 75.9W",
    "area-khoqe": "Northeast 40.6N 72.4W",
    "area-kienc": "Northeast 41.0N 78.8W",
    "area-knnck": "Northeast 43.6N 70.2W",
    "area-ksvok": "Northeast 46.2N 70.2W",
    "new-york-klwlh": "New York 42.8N 73.9W",
    "new-york-kmrrq": "New York 43.2N 77.8W",
}
US_SOUTH = {
    "area-jgnkc": "South 27.4N 90.9W",
    "area-joxuk": "South 31.5N 87.4W",
    "area-jpijt": "South 31.7N 91.4W",
    "area-jpnqt": "South 31.8N 95.2W",
    "area-jtfsu": "South 33.6N 80.3W",
    "area-jvgyd": "South 34.6N 83.7W",
    "area-jwxhr": "South 35.4N 99.6W",
    "area-jwxkh": "South 35.4N 92.9W",
    "area-jzebm": "South 36.5N 87.4W",
    "area-jzovt": "South 36.7N 78.6W",
    "area-kehjk": "South 39.1N 76.0W",
    "area-kfcph": "South 39.5N 81.0W",
    "florida-jdqyx": "Florida 26.1N 82.4W",
    "florida-jgyev": "Florida 27.7N 81.0W",
    "florida-jkkrg": "Florida 29.4N 84.8W",
    "georgia-jrelb": "Georgia 32.7N 83.2W",
    "north-carolina-jwmyj": "North Carolina 35.2N 79.9W",
    "texas-jhiqb": "Texas 27.9N 95.8W",
    "texas-jizef": "Texas 28.7N 99.8W",
    "texas-jmazp": "Texas 30.1N 103.8W",
    "texas-jpsza": "Texas 31.9N 95.7W",
    "texas-jtqal": "Texas 33.9N 104.4W",
    "texas-jtqcd": "Texas 33.9N 100.0W",
    "virginia-kcasz": "Virginia 37.9N 79.4W",
}
AUSTRALIA = {
    "australian-capital-territory-ehpxq": "Canberra 35.5S 149.0E",
    "new-south-wales-eilfs": "New South Wales 35.1S 149.6E",
    "new-south-wales-ekbtx": "New South Wales 34.4S 145.7E",
    "new-south-wales-ekmjp": "New South Wales 34.1S 142.6E",
    "new-south-wales-erllh": "New South Wales 30.8S 142.6E",
    "new-south-wales-erlmn": "New South Wales 30.8S 145.7E",
    "new-south-wales-erqwe": "New South Wales 30.7S 148.9E",
    "new-south-wales-esboi": "New South Wales 30.5S 152.1E",
    "northern-territory-fetky": "Northern Territory 24.2S 131.2E",
    "northern-territory-fetmr": "Northern Territory 24.2S 135.8E",
    "northern-territory-fmnwf": "Northern Territory 20.4S 135.8E",
    "northern-territory-fuiea": "Northern Territory 16.6S 131.2E",
    "northern-territory-fuift": "Northern Territory 16.7S 135.7E",
    "northern-territory-gbxgq": "Northern Territory 13.0S 135.3E",
    "northern-territory-gccnq": "Northern Territory 12.9S 131.4E",
    "queensland-ezvwf": "Queensland 26.6S 147.7E",
    "queensland-ezvxs": "Queensland 26.7S 151.6E",
    "queensland-fabbr": "Queensland 26.6S 139.9E",
    "queensland-fabde": "Queensland 26.6S 143.8E",
    "queensland-filov": "Queensland 22.5S 151.0E",
    "queensland-fkcah": "Queensland 21.6S 139.9E",
    "queensland-fkcbu": "Queensland 21.7S 143.8E",
    "queensland-fkcdf": "Queensland 21.7S 147.5E",
    "queensland-ftsie": "Queensland 17.0S 140.4E",
    "queensland-fudat": "Queensland 16.8S 144.7E",
    "queensland-gejhc": "Queensland 11.7S 142.9E",
    "south-australia-efonf": "South Australia 36.6S 139.1E",
    "south-australia-ekrph": "South Australia 34.1S 135.3E",
    "south-australia-elshb": "South Australia 33.5S 139.1E",
    "south-australia-erlhc": "South Australia 30.7S 131.6E",
    "south-australia-ervzm": "South Australia 30.5S 135.4E",
    "south-australia-evdgi": "South Australia 29.0S 139.2E",
    "south-australia-eviki": "South Australia 28.8S 127.7E",
    "south-australia-eyfbu": "South Australia 27.5S 135.4E",
    "south-australia-eykiu": "South Australia 27.3S 131.7E",
    "tasmania-dvdai": "Tasmania 41.6S 146.1E",
    "victoria-edssj": "Victoria 37.5S 147.7E",
    "victoria-eftxg": "Victoria 36.4S 143.2E",
    "western-australia-enynm": "Western Australia 32.5S 116.7E",
    "western-australia-enyoua": "Western Australia 33.7S 120.1E",
    "western-australia-enyoub": "Western Australia 31.2S 120.1E",
    "western-australia-eppfv": "Western Australia 31.6S 123.6E",
    "western-australia-erfwy": "Western Australia 30.8S 127.2E",
    "western-australia-evswo": "Western Australia 28.6S 115.5E",
    "western-australia-ewdpa": "Western Australia 28.5S 119.5E",
    "western-australia-ezkwca": "Western Australia 28.0S 123.8E",
    "western-australia-faaxh": "Western Australia 26.6S 128.5E",
    "western-australia-fblzh": "Western Australia 25.8S 115.0E",
    "western-australia-fbmbb": "Western Australia 25.8S 119.6E",
    "western-australia-filbd": "Western Australia 22.5S 115.3E",
    "western-australia-fjbca": "Western Australia 22.1S 119.3E",
    "western-australia-fjrcx": "Western Australia 21.8S 123.1E",
    "western-australia-fjwmx": "Western Australia 21.8S 127.1E",
    "western-australia-fusrz": "Western Australia 16.5S 123.5E",
    "western-australia-fustk": "Western Australia 16.4S 127.2E",
}
PACIFIC = {
    "pac-new-caledonia": "New Caledonia",
    "pac-fiji": "Fiji",
    "pac-vanuatu-south": "Vanuatu South",
    "pac-vanuatu-north": "Vanuatu North",
    "pac-tahiti": "Tahiti and Society Islands",
    "pac-solomon-west": "Solomon Islands West",
    "pac-solomon-central": "Solomon Islands Central",
    "pac-png-gmyyq": "Papua New Guinea 7.5S 143.2E",
    "pac-png-gjbvt": "Papua New Guinea 9.4S 148.2E",
    "pac-png-goeze": "Papua New Guinea 7.0S 147.9E",
    "pac-png-gtiay": "Papua New Guinea 4.5S 143.3E",
    "pac-png-gylem": "Papua New Guinea 2.0S 143.2E",
    "pac-png-gveaw": "Papua New Guinea 3.5S 147.9E",
    "pac-png-gigpg": "Papua New Guinea 9.8S 151.6E",
    "pac-png-gjrxp": "Papua New Guinea 9.1S 154.5E",
    "pac-png-guiuv": "Papua New Guinea 4.0S 152.5E",
    "pac-png-grbrf": "Papua New Guinea 5.6S 157.2E",
}
MAINLAND = {
    "ca-costa-rica": "Costa Rica",
    "ca-el-salvador": "El Salvador",
    "ca-honduras": "Honduras",
    "ca-nicaragua": "Nicaragua",
    "ca-panama": "Panama",
}
CARIBBEAN = {
    "carib-jamaica": "Jamaica",
    "carib-haiti": "Haiti",
    "carib-dominican-republic": "Dominican Republic",
    "carib-puerto-rico": "Puerto Rico",
    "carib-trinidad-and-tobago": "Trinidad and Tobago",
    "carib-bahamas": "Bahamas (Nassau and Grand Bahama)",
    "carib-barbados": "Barbados",
    "carib-guadeloupe": "Guadeloupe",
    "carib-martinique": "Martinique",
    "carib-curacao": "Curacao",
}
SA_ARGENTINA = {
    "sa-buenos-aires-city-ejitz": "Buenos Aires City 34.6S 58.4W",
    "sa-buenos-aires-eaikk": "Buenos Aires 39.1S 61.8W",
    "sa-buenos-aires-ecjsg": "Buenos Aires 38.0S 58.5W",
    "sa-buenos-aires-ehxmu": "Buenos Aires 35.3S 58.4W",
    "sa-buenos-aires-eicty": "Buenos Aires 35.2S 61.7W",
    "sa-catamarca-exwto": "Catamarca 27.6S 66.7W",
    "sa-chaco-fayss": "Chaco 26.0S 60.9W",
    "sa-chubut-dqhiq": "Chubut 44.0S 69.9W",
    "sa-chubut-dqhkg": "Chubut 44.0S 65.7W",
    "sa-cordoba-eljyq": "Cordoba 33.6S 63.5W",
    "sa-cordoba-erdbl": "Cordoba 30.9S 63.8W",
    "sa-corrientes-evaip": "Corrientes 29.0S 57.6W",
    "sa-entre-rios-eolxf": "Entre Rios 32.1S 59.3W",
    "sa-formosa-fboss": "Formosa 25.8S 59.4W",
    "sa-formosa-fgbwi": "Formosa 23.6S 60.8W",
    "sa-jujuy-fgrtv": "Jujuy 23.2S 65.7W",
    "sa-la-pampa-ecegz": "La Pampa 38.2S 65.8W",
    "sa-la-pampa-egmcr": "La Pampa 36.1S 65.8W",
    "sa-la-rioja-estpu": "La Rioja 30.0S 67.4W",
    "sa-mendoza-egbkt": "Mendoza 36.2S 68.5W",
    "sa-mendoza-eluns": "Mendoza 33.5S 68.3W",
    "sa-misiones-ezifj": "Misiones 26.8S 54.8W",
    "sa-neuquen-ebdpc": "Neuquen 38.7S 69.9W",
    "sa-rio-negro-dybub": "Rio Negro 40.1S 65.0W",
    "sa-rio-negro-dyrrs": "Rio Negro 39.8S 69.6W",
    "sa-salta-fdkoa": "Salta 24.9S 66.8W",
    "sa-salta-fevwj": "Salta 24.1S 63.8W",
    "sa-san-juan-ersyz": "San Juan 30.5S 68.7W",
    "sa-san-luis-ektyg": "San Luis 33.9S 66.2W",
    "sa-santa-cruz-dcjfc": "Santa Cruz 50.8S 70.4W",
    "sa-santa-cruz-dixpn": "Santa Cruz 47.6S 71.2W",
    "sa-santa-cruz-dixqy": "Santa Cruz 47.6S 67.6W",
    "sa-santa-fe-enape": "Santa Fe 32.8S 61.4W",
    "sa-santa-fe-etuis": "Santa Fe 29.6S 60.5W",
    "sa-santiago-del-estero-ewwen": "Santiago Del Estero 28.0S 63.4W",
    "sa-tierra-del-fuego-cwaeh": "Tierra Del Fuego 53.9S 66.5W",
    "sa-tucuman-eyxkk": "Tucuman 27.0S 65.3W",
}
SA_BRAZIL_NORTH = {
    "sa-central-west-fjdvd": "Central-West 22.0S 55.9W",
    "sa-central-west-fkzus": "Central-West 21.1S 52.2W",
    "sa-central-west-frtlm": "Central-West 17.8S 58.6W",
    "sa-central-west-frtmt": "Central-West 17.8S 55.2W",
    "sa-central-west-fsjnl": "Central-West 17.5S 51.8W",
    "sa-central-west-fszod": "Central-West 17.2S 48.5W",
    "sa-central-west-fzdif": "Central-West 14.2S 47.9W",
    "sa-central-west-fzipd": "Central-West 14.2S 51.8W",
    "sa-central-west-gajcs": "Central-West 13.6S 58.9W",
    "sa-central-west-gajeb": "Central-West 13.6S 55.5W",
    "sa-central-west-gfmix": "Central-West 11.1S 52.0W",
    "sa-central-west-ghnoc": "Central-West 10.2S 55.7W",
    "sa-central-west-giytv": "Central-West 9.4S 59.6W",
    "sa-north-gfgws": "North 11.3S 61.8W",
    "sa-north-gfmkq": "North 11.1S 47.5W",
    "sa-north-gfrrz": "North 11.1S 50.5W",
    "sa-north-gghls": "North 10.8S 65.2W",
    "sa-north-giyqk": "North 9.4S 68.5W",
    "sa-north-gkjwj": "North 8.8S 71.9W",
    "sa-north-gnwqu": "North 7.0S 54.7W",
    "sa-north-gomow": "North 6.8S 58.2W",
    "sa-north-gorzy": "North 6.7S 51.3W",
    "sa-north-gosbe": "North 6.7S 48.1W",
    "sa-north-goxdc": "North 6.6S 65.1W",
    "sa-north-goxel": "North 6.6S 61.6W",
    "sa-north-gqczf": "North 5.9S 72.0W",
    "sa-north-gqdao": "North 5.9S 68.6W",
    "sa-north-gwwtz": "North 2.7S 68.1W",
    "sa-north-gxsfq": "North 2.2S 58.2W",
    "sa-north-gxsgz": "North 2.2S 54.7W",
    "sa-north-gxsii": "North 2.3S 51.2W",
    "sa-north-gxsjq": "North 2.3S 47.7W",
    "sa-north-gynlg": "North 1.8S 64.0W",
    "sa-north-gynmh": "North 1.9S 61.3W",
    "sa-north-hdfwk": "North 0.5N 67.7W",
    "sa-north-herit": "North 1.2N 54.5W",
    "sa-north-hgnie": "North 2.0N 51.2W",
    "sa-north-hhdcq": "North 2.4N 63.9W",
    "sa-north-hhdev": "North 2.4N 58.3W",
    "sa-north-hijcl": "North 2.9N 61.2W",
    "sa-northeast-fvggl": "Northeast 16.2S 40.0W",
    "sa-northeast-fzdju": "Northeast 14.2S 43.7W",
    "sa-northeast-gebgj": "Northeast 11.9S 39.8W",
    "sa-northeast-gfbxs": "Northeast 11.4S 37.1W",
    "sa-northeast-gfhdp": "Northeast 11.2S 43.8W",
    "sa-northeast-gllag": "Northeast 8.3S 36.5W",
    "sa-northeast-gmayh": "Northeast 8.0S 40.0W",
    "sa-northeast-gmwds": "Northeast 7.6S 46.3W",
    "sa-northeast-gmwex": "Northeast 7.6S 43.3W",
    "sa-northeast-grjlp": "Northeast 5.4S 36.6W",
    "sa-northeast-gszzz": "Northeast 4.5S 40.0W",
    "sa-northeast-gvlwe": "Northeast 3.3S 43.5W",
    "sa-northeast-gvrdh": "Northeast 3.2S 47.0W",
}
SA_BRAZIL_SOUTH = {
    "sa-south-eobic": "South 32.4S 54.6W",
    "sa-south-eowqz": "South 32.0S 51.8W",
    "sa-south-etukr": "South 29.6S 55.4W",
    "sa-south-etzuw": "South 29.4S 50.9W",
    "sa-south-eznog": "South 26.7S 53.7W",
    "sa-south-eznpr": "South 26.8S 50.0W",
    "sa-south-ffgrk": "South 23.9S 53.1W",
    "sa-south-ffgsq": "South 24.0S 49.9W",
    "sa-southeast-ffblg": "Southeast 24.0S 47.2W",
    "sa-southeast-finxo": "Southeast 22.4S 51.1W",
    "sa-southeast-fkpfs": "Southeast 21.4S 47.2W",
    "sa-southeast-fkupl": "Southeast 21.2S 43.8W",
    "sa-southeast-flkpx": "Southeast 20.9S 41.1W",
    "sa-southeast-fpciy": "Southeast 19.2S 49.6W",
    "sa-southeast-fsoxx": "Southeast 17.4S 46.7W",
    "sa-southeast-ftpqj": "Southeast 17.0S 41.0W",
    "sa-southeast-fukxd": "Southeast 16.6S 43.8W",
}
SA_CHILE = {
    "sa-antofagasta-fgbtf": "Antofagasta 23.5S 68.9W",
    "sa-araucania-ebiws": "Araucania 38.6S 72.2W",
    "sa-arica-y-parinacota-fqsqx": "Arica Y Parinacota 18.4S 69.7W",
    "sa-atacama-eycar": "Atacama 27.5S 70.2W",
    "sa-aysen-disgd": "Aysen 47.7S 73.6W",
    "sa-aysen-dogaz": "Aysen 45.0S 72.6W",
    "sa-biobio-edplr": "Biobio 37.5S 72.5W",
    "sa-coquimbo-ernps": "Coquimbo 30.7S 70.8W",
    "sa-los-lagos-dtzdu": "Los Lagos 42.1S 72.9W",
    "sa-los-rios-dygzp": "Los Rios 40.0S 72.7W",
    "sa-magallanes-cujnu": "Magallanes 54.6S 68.5W",
    "sa-magallanes-cvutl": "Magallanes 53.9S 72.6W",
    "sa-magallanes-czbzu": "Magallanes 52.3S 70.1W",
    "sa-magallanes-dcdvj": "Magallanes 50.8S 73.6W",
    "sa-maule-ehhih": "Maule 35.6S 71.6W",
    "sa-nuble-efgbo": "Nuble 36.6S 71.9W",
    "sa-o-higgins-ejtgb": "O Higgins 34.4S 71.1W",
    "sa-santiago-elpeh": "Santiago 33.6S 70.8W",
    "sa-tarapaca-fmvmg": "Tarapaca 20.3S 69.4W",
    "sa-valparaiso-empuo": "Valparaiso 33.0S 70.9W",
}
SA_PARAGUAY = {
    "sa-paraguay-fbzkx": "Paraguay 25.5S 56.0W",
    "sa-paraguay-fckam": "Paraguay 25.4S 59.6W",
    "sa-paraguay-fkpal": "Paraguay 21.4S 60.9W",
    "sa-paraguay-fkpbu": "Paraguay 21.4S 57.3W",
}
SA_VENEZUELA = {
    "sa-venezuela-hhntp": "Venezuela 2.6N 63.9W",
    "sa-venezuela-hijaf": "Venezuela 2.9N 67.0W",
    "sa-venezuela-hpicv": "Venezuela 6.3N 64.7W",
    "sa-venezuela-hpiea": "Venezuela 6.3N 61.5W",
    "sa-venezuela-hpnkb": "Venezuela 6.5N 67.8W",
    "sa-venezuela-hqyqc": "Venezuela 7.1N 71.0W",
    "sa-venezuela-hwhft": "Venezuela 9.8N 61.5W",
    "sa-venezuela-hwrvj": "Venezuela 10.0N 64.8W",
    "sa-venezuela-hxckz": "Venezuela 10.1N 68.2W",
    "sa-venezuela-hxnaq": "Venezuela 10.3N 71.6W",
}
SA_GUIANAS = {
    "sa-guyana-hizcw": "Guyana 3.3N 58.5W",
    "sa-guyana-hpyeh": "Guyana 6.6N 59.3W",
    "sa-guyane-hkkmf": "Guyane 4.0N 53.1W",
    "sa-suriname-hkvcb": "Suriname 4.2N 55.8W",
}
BY_REGION = {"guianas": SA_GUIANAS, "venezuela": SA_VENEZUELA, "paraguay": SA_PARAGUAY, "chile": SA_CHILE, "brazil-south": SA_BRAZIL_SOUTH, "brazil-north": SA_BRAZIL_NORTH, "argentina": SA_ARGENTINA, "caribbean": CARIBBEAN, "mainland": MAINLAND, "pacific": PACIFIC, "australia": AUSTRALIA, "us-west": US_WEST, "us-midwest": US_MIDWEST, "us-northeast": US_NORTHEAST, "us-south": US_SOUTH,
             "italy": REGIONS, "switzerland": SWISS, "france": FRANCE, "spain": SPAIN, "poland": POLAND,
             "malaysia": MALAYSIA, "brunei": BRUNEI, "philippines": PHILIPPINES, "indonesia": INDONESIA, "canada-west": CANADA_WEST, "canada-east": CANADA_EAST, "mexico": MEXICO, "germany": GERMANY,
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

    for continent in ("europe", "asia", "north-america", "central-america", "south-america", "oceania"):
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
