# Server für den Abgleich

PocketBase aus `thirdparty/pocketbase`, dazu zwei eigene Ordner, die es beim Start einliest:

- `pb_migrations`: die Tabellen. `eintraege` ist der heutige Stand, `verlauf` die Historie, in der nur angehängt wird.
- `pb_hooks`: Registrierung mit Einladungscode, Abgleich, Bilder

## Starten

Auf dem Mac im Projektordner, kopiert nur die beiden Ordner für den Server (auch nach Änderungen):

    rsync -avR --exclude .claude --exclude .env packaging/server thirdparty/pocketbase ich@tagwerk.heyn.dev:tagwerk/

Auf dem Server:

    cd ~/tagwerk/packaging/server
    cp .env.beispiel .env        # und darin einen eigenen Einladungscode eintragen
    docker compose up -d --build

Mit dem Code legt man sich in der App unter Einstellungen ein Konto an. Danach genügen E-Mail und Passwort.

## Aus dem Internet erreichbar machen

Port 8090 ist absichtlich nur auf dem Server selbst offen. Davor gehört ein Proxy mit HTTPS. Mit Caddy im Caddyfile:

    tagwerk.heyn.dev {
        reverse_proxy 127.0.0.1:8090
    }

Die Subdomain muss im DNS auf den Server zeigen. Läuft Caddy selbst in einem Container ohne `network_mode: host`,
erreicht er 127.0.0.1 des Servers nicht. Dann beide in ein gemeinsames Docker-Netz hängen und
`reverse_proxy tagwerk-server-1:8090` eintragen.

Über einen Proxy antwortet der Server nur auf das, was die App braucht. Die Verwaltung ist von außen nicht erreichbar.

## Verwaltung

Einmal einen Verwalter anlegen, mit eigenem Passwort:

    docker compose exec server /pb/pocketbase superuser upsert ich@heyn.dev 'EIN-LANGES-PASSWORT'

Vom Mac aus `ssh -L 8090:127.0.0.1:8090 ich@tagwerk.heyn.dev` starten, dann http://localhost:8090/_/ öffnen. Dort kannst du Tabellen ansehen,
Konten löschen und vergessene Passwörter neu setzen. Einträge und Historie sind dort nur zum Lesen da.

Handy verloren: Passwort ändern, danach müssen sich alle Geräte neu anmelden.

## Aktualisieren und sichern

- Neue Version: das Submodul aktualisieren und `docker compose up -d --build`. Vor Version 1.0 vorher das CHANGELOG lesen.
- Die Daten liegen im Docker-Volume `tagwerk_daten`. Sicherungen lassen sich in der Verwaltung unter Settings > Backups
  einrichten, sie gehören zusätzlich an einen anderen Ort.
