# SPDX-License-Identifier: GPL-3.0-only
"""The app's pages in German, for a Mac that speaks it.

menu_state.py, race_result.py and race_hud.py describe the game in English. A
page is translated as a whole, just before the app gets it. What is missing here
stays as it is.
"""
from functools import lru_cache
import re

WORDS = {
    # Pages
    "Main menu": "Hauptmenü", "Your name": "Dein Name", "Track": "Strecke", "Car": "Auto", "Transmission": "Getriebe", "Settings": "Einstellungen",
    "High scores": "Bestzeiten", "League": "Liga", "Congratulations": "Glückwunsch", "Better luck next time": "Nächstes Mal mehr Glück",
    "Standings": "Zwischenstand", "Setup": "Abstimmung", "Multiplayer": "Zu mehreren", "Result": "Ergebnis", "Loading": "Lädt",
    # What there is to drive, and where
    "Championship": "Meisterschaft", "Time attack": "Zeitfahren", "Two players": "Zu zweit",
    "Canada": "Kanada", "Italy": "Italien", "Sweden": "Schweden", "Stadium": "Stadion",
    "One race against five opponents": "Ein Rennen gegen fünf andere Autos", "Four leagues, race after race": "Vier Ligen, Rennen für Rennen",
    "Alone against the clock": "Allein gegen die Uhr", "Two cars on a split screen": "Zwei Autos auf geteiltem Bildschirm",
    "Against a friend: one screen, a network or a serial cable": "An einem Bildschirm, im Netzwerk oder über Kabel",
    "Gearbox, laps, opponents, sound and high scores": "Getriebe, Runden, Konkurrenz, Musik und Bestzeiten",
    "Split screen": "Geteilter Bildschirm", "Network game": "Netzwerk", "Serial cable": "Serielles Kabel",
    # Settings
    "Detail level": "Detailgrad", "Low": "Niedrig", "Medium": "Mittel", "High": "Hoch", "Laps": "Runden", "Arcade opponents": "Konkurrenz in Arcade",
    "Rookie": "Leicht", "Pro": "Schwer", "Multiplayer opponents": "Weitere Autos zu zweit", "Ghost car in time attack": "Geisterauto im Zeitfahren",
    "Damage": "Schäden", "Music": "Musik", "On": "An", "Off": "Aus", "Show": "Anzeigen", "Automatic": "Automatik", "Manual": "Manuell",
    # Cars
    "Top speed": "Spitze", "Drive": "Antrieb", "Four-wheel drive": "Allradantrieb", "Front-wheel drive": "Frontantrieb",
    "Handling": "Fahrverhalten", "Brakes": "Bremsen", "Tire type": "Reifenart", "Tire pressure": "Reifendruck",
    "Front suspension": "Federung vorn", "Rear suspension": "Federung hinten", "Save": "Speichern", "Change setup": "Abstimmung ändern",
    # Courses
    "Surface": "Untergrund", "Difficulty": "Schwierigkeit", "Dirt": "Erde", "dirt": "Erde", "gravel": "Schotter", "stone": "Stein", "asphalt": "Asphalt",
    "grass": "Gras", "Snow": "Schnee", "ice": "Eis", "Best time": "Bestzeit", "Best lap": "Beste Runde", "Next race": "Nächstes Rennen",
    # High scores and results
    "Total time": "Gesamtzeit", "Lap time": "Rundenzeit", "Every distance": "Alle Distanzen", "Place": "Platz", "Finish": "Im Ziel",
    "Congratulations!": "Glückwunsch!", "New record": "Neuer Rekord",
    # What to do
    "Resume": "Weiter", "Restart": "Neu starten", "CD player": "CD-Spieler", "Exit": "Beenden", "Race": "Rennen", "Free run": "Freies Fahren",
    "Replay": "Wiederholung", "Race again": "Noch einmal", "Continue": "Weiter", "Leave": "Verlassen", "Yes": "Ja", "No": "Nein",
    "Exit Screamer Rally?": "Screamer Rally beenden?", "Leave the league?": "Liga verlassen?",
    "Choose": "Wählen", "Select": "Bestätigen", "Back": "Zurück", "Change": "Ändern", "Done": "Fertig", "Scroll": "Blättern",
    "Take over": "Übernehmen", "Type": "Tippen",
}
CAMERAS = {"External": "Strecke", "In-car": "Cockpit", "Back": "Hinten", "Bonnet": "Haube", "Near": "Nah"}
NOTICES = {"No HD view: this race could not be prepared": "Keine HD-Ansicht: Dieses Rennen ließ sich nicht vorbereiten",
           "Preparing the HD view\u2026": "Die HD-Ansicht wird vorbereitet \u2026"}
PATTERNS = tuple((re.compile(pattern), result) for pattern, result in (
    (r"Player (\d)", r"Name \1"), (r"1 lap", "1 Runde"), (r"(\d+) laps", r"\1 Runden"), (r"Custom (\d)", r"Eigene \1"),
    (r"League (\d)", r"Liga \1"), (r"Race (\d)", r"Rennen \1"), (r"race (\d) of (\d)", r"Rennen \1 von \2"), (r"(\d) of (\d) races", r"\1 von \2 Rennen"),
    (r"(\d)(?:st|nd|rd|th)", r"Platz \1"), (r"(\d)(?:st|nd|rd|th) of (\d)", r"\1. von \2"), (r"(\d+) pts?", r"\1 Pkt.")))


@lru_cache(1024)
def say(text):
    """One text, or each part of a list with commas."""
    if text in WORDS:
        return WORDS[text]
    for pattern, result in PATTERNS:
        match = pattern.fullmatch(text)
        if match:
            return match.expand(result)
    return ", ".join(map(say, text.split(", "))) if ", " in text else text


def page(menu):
    """The same page in German. The names of players in it stay as they are."""
    def each(items, *keys):
        return [{key: say(value) if key in keys and value else value for key, value in item.items()} for item in items]

    result = dict(menu)
    for key in ("title", "over"):
        if menu.get(key):
            result[key] = say(menu[key])
    for key, texts in (("rows", ("text", "value")), ("choices", ("text", "value")), ("cards", ("text", "note")), ("facts", ("label", "value")), ("tiles", ("label", "value"))):
        if menu.get(key):
            result[key] = each(menu[key], *texts)
    for fact in result.get("facts") or ():
        if fact.get("note") == "New record":
            fact["note"] = say(fact["note"])
    if menu.get("hints"):
        result["hints"] = [[*hint[:-1], say(hint[-1])] for hint in menu["hints"]]
    if menu.get("dialog"):
        result["dialog"] = dict(menu["dialog"], text=say(menu["dialog"]["text"]), options=[say(option) for option in menu["dialog"]["options"]])
    if menu.get("table"):       # the fifth column has the points
        result["table"] = dict(menu["table"], rows=[[*row[:4], *map(say, row[4:])] for row in menu["table"]["rows"]])
    return result


def instruments(values):
    return dict(values, camera=CAMERAS.get(values["camera"], values["camera"])) if values.get("camera") else values


def notice(text):
    if text and text not in NOTICES and text.startswith("No HD view: "):
        return "Keine HD-Ansicht: " + text.removeprefix("No HD view: ")
    return NOTICES.get(text, text)
