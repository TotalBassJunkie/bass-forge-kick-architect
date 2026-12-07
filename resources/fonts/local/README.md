# Lokale Testschriften

Dieser Ordner ist **nicht** Teil des Repos (siehe `.gitignore`) und wird nicht
mit dem Plugin ausgeliefert.

Fuer die lokale Sichtpruefung der Display-Schrift liegt hier optional:

    AbsolutRed-BlackItalic.ttf

**Lizenzhinweis:** Absolut Red stammt von ingoFonts (Ingo Zimmermann) und ist
laut Vertriebsseite nur fuer den privaten Gebrauch freigegeben. Eine
kommerzielle Nutzung oder Weitergabe verlangt eine Lizenz des Autors. Deshalb
darf die Datei nicht eingecheckt und nicht in ein Release-Paket uebernommen
werden.

Gesucht wird die Datei zur Laufzeit an drei Stellen:

1. `<Programmordner>/fonts/AbsolutRed-BlackItalic.ttf`
2. `<Arbeitsordner>/resources/fonts/local/AbsolutRed-BlackItalic.ttf`
3. `%APPDATA%/BassForgeKickArchitect/fonts/AbsolutRed-BlackItalic.ttf`
   (funktioniert auch fuer das VST3 in einer DAW)

Fehlt sie, benutzt das Plugin wie bisher **Bebas Neue** als Display-Schrift.
Alle anderen Schriften (Archivo) bleiben unveraendert.
