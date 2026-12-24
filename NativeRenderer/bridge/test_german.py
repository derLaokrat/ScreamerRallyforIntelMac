"""Every text that the pages can show has a German one."""
import unittest

import german
import menu_state as menu
import race_result

# The same in both languages.
SAME = {"Arcade", "Pause", "Normal", "Standard", "China", "Arizona", "Wales", "Sand", "1", "3", "5", "10", "Motrail", "Skendell", "Kino", "Sonell", "Shield",
        "Asphalt", "MAT", ""}


class German(unittest.TestCase):
    def test_all_choices_are_translated(self):
        texts = {text for name, _, surface, _ in menu.TRACKS for text in (name, *surface.split(", "))}
        texts |= {text for _, title, note in (*menu.MODES, menu.TWO_PLAYERS) for text in (title, note)}
        texts |= {text for name, choices in menu.SETTINGS for text in (name, *choices)}
        texts |= {text for name, _, drive in menu.CARS for text in (name, drive)}
        texts |= {*menu.LAPS, *menu.PAUSE, *race_result.ORDINALS}
        for text in texts-SAME:
            self.assertNotEqual(german.say(text), text)

    def test_numbers_and_lists(self):
        for english, translated in (("1 lap", "1 Runde"), ("10 laps", "10 Runden"), ("Dirt, gravel, stone", "Erde, Schotter, Stein"), ("League 2, race 1 of 4", "Liga 2, Rennen 1 von 4"),
                                    ("Best time, 3 laps", "Bestzeit, 3 Runden"), ("2nd", "Platz 2"), ("2nd of 6", "2. von 6"), ("10 pts", "10 Pkt."), ("1 pt", "1 Pkt."),
                                    ("Skendell, Custom 1", "Skendell, Eigene 1"), ("Arcade, China, 3 laps", "Arcade, China, 3 Runden"), ("Player 2", "Name 2"),
                                    ("MAT wins", "MAT gewinnt"), ("SAM ahead of MAT", "SAM vor MAT"), ("Best lap SAM", "Beste Runde SAM"), ("Two players, Sweden, 3 laps", "Zu zweit, Schweden, 3 Runden")):
            self.assertEqual(german.say(english), translated)

    def test_a_page_keeps_names_figures_and_its_original(self):
        page = {"screen": "result", "title": "Result", "over": "Arcade, Canada, 3 laps", "selected": None, "rows": [{"text": "Music", "value": "On", "locked": True}],
                "table": {"selected": 0, "rows": [["1", "LAP", "Kino", "3:21.60", "10 pts"]]}, "facts": [{"label": "Best lap", "value": "1:06.44", "note": "New record"}, {"label": "Difficulty", "stars": 3}],
                "dialog": {"text": "Leave the league?", "options": ["Yes", "No"], "selected": 1}, "hints": [["left", "right", "Choose"], ["enter", "Select"]]}
        before = repr(page)
        result = german.page(page)
        self.assertEqual(repr(page), before)
        self.assertEqual((result["title"], result["over"], result["selected"]), ("Ergebnis", "Arcade, Kanada, 3 Runden", None))
        self.assertEqual(result["rows"], [{"text": "Musik", "value": "An", "locked": True}])
        self.assertEqual(result["table"], {"selected": 0, "rows": [["1", "LAP", "Kino", "3:21.60", "10 Pkt."]]})
        self.assertEqual(german.page({"table": {"selected": None, "players": [1], "rows": [["1", "Off", "Kino", "3:21.60"]]}})["table"],
                         {"selected": None, "players": [1], "rows": [["1", "Off", "Kino", "3:21.60"]]})
        self.assertEqual(result["facts"], [{"label": "Beste Runde", "value": "1:06.44", "note": "Neuer Rekord"}, {"label": "Schwierigkeit", "stars": 3}])
        self.assertEqual(result["dialog"], {"text": "Liga verlassen?", "options": ["Ja", "Nein"], "selected": 1})
        self.assertEqual(result["hints"], [["left", "right", "Wählen"], ["enter", "Bestätigen"]])

    def test_notices(self):
        self.assertIsNone(german.notice(None))
        self.assertEqual(german.notice("Preparing the HD view\u2026"), "Die HD-Ansicht wird vorbereitet \u2026")
        self.assertEqual(german.notice("No HD view: disk full"), "Keine HD-Ansicht: disk full")


if __name__ == "__main__":
    unittest.main()
