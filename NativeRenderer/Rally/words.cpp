// SPDX-License-Identifier: GPL-3.0-only
#include "words.hpp"

#include <cctype>
#include <map>

#include "RaceHud.hpp"

namespace rally {

namespace {

const std::map<std::string, std::string>& words() {
    static const std::map<std::string, std::string> all = {
        {"Alone against the clock", "Allein gegen die Uhr"}, {"Arcade opponents", "Konkurrenz in Arcade"},
        {"Automatic", "Automatik"}, {"Back", "Zurück"}, {"Better luck next time", "Nächstes Mal mehr Glück"}, {"Best lap", "Beste Runde"}, {"Best time", "Bestzeit"},
        {"Brakes", "Bremsen"}, {"Canada", "Kanada"}, {"Car", "Auto"}, {"Championship", "Meisterschaft"},
        {"Change", "Ändern"}, {"Change setup", "Abstimmung ändern"}, {"Choose", "Wählen"}, {"Climb", "Höhenmeter"},
        {"Conditions", "Bedingungen"}, {"Congratulations", "Glückwunsch"}, {"Congratulations!", "Glückwunsch!"}, {"Continue", "Weiter"}, {"Damage", "Schäden"},
        {"Day", "Tag"}, {"Difficulty", "Schwierigkeit"}, {"Dirt", "Erde"}, {"Distance", "Distanz"}, {"Done", "Fertig"}, {"Drive", "Antrieb"},
        {"Easy", "Leicht"}, {"Easy championship", "Leichte Meisterschaft"}, {"Easy, medium or hard, with the final in the stadium", "Leicht, mittel oder schwer, mit dem Finale im Stadion"},
        {"Every distance", "Alle Distanzen"}, {"Exit", "Beenden"}, {"Exit Screamer Rally?", "Screamer Rally beenden?"},
        {"Finish", "Im Ziel"}, {"Fog", "Nebel"},
        {"Four-wheel drive", "Allradantrieb"}, {"Free run", "Freies Fahren"}, {"Front suspension", "Federung vorn"},
        {"Front-wheel drive", "Frontantrieb"},
        {"Gearbox, opponents, volume and high scores", "Getriebe, Konkurrenz, Lautstärke und Bestzeiten"},
        {"Ghost car in time attack", "Geisterauto im Zeitfahren"}, {"Go on with this championship?", "Diese Meisterschaft fortsetzen?"}, {"Gravel", "Schotter"},
        {"Handling", "Fahrverhalten"}, {"Hard", "Schwer"}, {"Hard championship", "Schwere Meisterschaft"},
        {"High scores", "Bestzeiten"}, {"Italy", "Italien"}, {"Lap time", "Rundenzeit"}, {"Laps", "Runden"}, {"Laps and weather", "Runden und Wetter"}, {"Length", "Länge"},
        {"Loading", "Lädt"}, {"Main menu", "Hauptmenü"}, {"Manual", "Manuell"},
        {"Medium", "Mittel"}, {"Medium championship", "Mittlere Meisterschaft"},
        {"Multiplayer opponents", "Konkurrenz zu zweit"}, {"Music", "Musik"}, {"Name", "Name"},
        {"New record", "Neuer Rekord"}, {"Next race", "Nächstes Rennen"}, {"Night", "Nacht"}, {"Night or fog", "Nacht oder Nebel"}, {"No", "Nein"}, {"Off", "Aus"}, {"On", "An"},
        {"One race against five opponents", "Ein Rennen gegen fünf andere Autos"}, {"Open now", "Jetzt offen"}, {"Opponents", "Konkurrenz"}, {"Place", "Platz"}, {"Pro", "Schwer"},
        {"Quit", "Beenden"}, {"Rain", "Regen"}, {"Race again", "Noch einmal"}, {"Races", "Rennen"}, {"Replay", "Wiederholung"}, {"Rear suspension", "Federung hinten"},
        {"Restart", "Neu starten"}, {"Result", "Ergebnis"}, {"Resume", "Weiter"}, {"Rookie", "Leicht"},
        {"Save", "Speichern"}, {"Scroll", "Blättern"}, {"Select", "Bestätigen"}, {"Settings", "Einstellungen"},
        {"Setup", "Abstimmung"}, {"Show", "Anzeigen"}, {"Snow", "Schnee"}, {"Sounds", "Geräusche"}, {"Stadium", "Stadion"},
        {"Standings", "Zwischenstand"}, {"Start", "Start"}, {"Start again", "Neu beginnen"},
        {"Starting", "Startet"}, {"Surface", "Untergrund"}, {"Sweden", "Schweden"}, {"Take over", "Übernehmen"},
        {"Time and weather", "Tageszeit/Wetter"}, {"Time attack", "Zeitfahren"}, {"Tire pressure", "Reifendruck"}, {"Tire type", "Reifenart"},
        {"Top speed", "Spitze"}, {"Total time", "Gesamtzeit"}, {"Track", "Strecke"}, {"Transmission", "Getriebe"},
        {"Two cars on a split screen", "Zwei Autos auf geteiltem Bildschirm"}, {"Two players", "Zu zweit"},
        {"Type", "Tippen"}, {"Won", "Gewonnen"}, {"Yes", "Ja"}, {"Your name", "Dein Name"}, {"asphalt", "Asphalt"}, {"dirt", "Erde"},
        {"grass", "Gras"}, {"gravel", "Schotter"}, {"ice", "Eis"}, {"snow", "Schnee"}, {"stone", "Stein"},
    };
    return all;
}

/// "3 laps", "Custom 2".
std::string counted(const std::string& text) {
    const size_t gap = text.find(' ');
    if (gap == std::string::npos) {
        const bool place = text.size() == 3 && std::isdigit(static_cast<unsigned char>(text[0])) && std::isalpha(static_cast<unsigned char>(text[1]));
        return place ? "Platz " + text.substr(0, 1) : text;      // "1st"
    }
    const std::string first = text.substr(0, gap), rest = text.substr(gap + 1);
    const auto number = [](const std::string& s) {
        for (char c : s)
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        return !s.empty();
    };
    if (number(first) && (rest == "lap" || rest == "laps")) return first + (rest == "lap" ? " Runde" : " Runden");
    if (first == "Custom" && number(rest)) return "Eigene " + rest;
    if (first == "Race" && number(rest)) return "Rennen " + rest;
    if (number(first) && (rest == "pt" || rest == "pts")) return first + " Pkt.";
    if (number(first) && (rest == "race" || rest == "races")) return first + " Rennen";
    if (text.ends_with(" wins")) return text.substr(0, text.size() - 5) + " gewinnt";
    if (const size_t ahead = text.find(" ahead of "); ahead != std::string::npos) return text.substr(0, ahead) + " vor " + text.substr(ahead + 10);
    if (text.starts_with("Best lap ")) return "Beste Runde " + text.substr(9);
    // "race 1 of 4", "1 of 4 races"
    if (const size_t of = text.find(" of "); of != std::string::npos) {
        if (first == "race") return "Rennen " + text.substr(5, of - 5) + " von " + text.substr(of + 4);
        if (text.ends_with(" races")) return text.substr(0, of) + " von " + text.substr(of + 4, text.size() - of - 10) + " Rennen";
    }
    // "2nd of 6"
    if (std::isdigit(static_cast<unsigned char>(first[0])) && rest.starts_with("of ")) return first.substr(0, 1) + ". von " + rest.substr(3);
    return text;
}

}  // namespace

std::string say(const std::string& english) {
    if (!RaceHud::german) return english;
    if (const auto found = words().find(english); found != words().end()) return found->second;
    if (const size_t comma = english.find(", "); comma != std::string::npos)
        return say(english.substr(0, comma)) + ", " + say(english.substr(comma + 2));
    return counted(english);
}

std::string number_text(int number, int decimals) {
    const char point = RaceHud::german ? ',' : '.', group = RaceHud::german ? '.' : ',';
    std::string digits = std::to_string(number), behind;
    if (decimals > 0) {
        if (int(digits.size()) <= decimals) digits.insert(0, size_t(decimals) + 1 - digits.size(), '0');
        behind = point + digits.substr(digits.size() - size_t(decimals));
        digits.resize(digits.size() - size_t(decimals));
    }
    for (int at = int(digits.size()) - 3; at > 0; at -= 3) digits.insert(size_t(at), 1, group);
    return digits + behind;
}

}  // namespace rally
