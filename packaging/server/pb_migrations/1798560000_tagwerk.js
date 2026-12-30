/// <reference path="../pb_data/types.d.ts" />
// Legt beim ersten Start alle Tabellen an. Spätere Änderungen kommen in eine neue Datei, diese bleibt, wie sie ist.
migrate((app) => {
    // Konten: anmelden, Passwort ändern und Token erneuern kann PocketBase schon.
    // Neue Konten entstehen nur über /api/tagwerk/konto, dort wird der Einladungscode geprüft.
    const users = app.findCollectionByNameOrId("users")
    users.listRule = null
    users.viewRule = "id = @request.auth.id"
    users.createRule = null
    users.updateRule = "id = @request.auth.id"
    users.deleteRule = null
    users.oauth2.enabled = false
    users.oauth2.mappedFields.avatarURL = ""
    users.fields.removeByName("avatar")
    users.fields.getByName("password").min = 10
    users.authAlert.enabled = false // braucht einen Mailserver
    users.authToken.duration = 90 * 86400 // die App erneuert es laufend
    app.save(users)

    // Alle Regeln bleiben leer (null): Geräte kommen nur über pb_hooks/tagwerk.pb.js an diese Tabellen.
    const owner = { name: "nutzer", type: "relation", required: true, collectionId: users.id, maxSelect: 1, cascadeDelete: true }

    // Der heutige Stand. "schluessel" ist zum Beispiel "v2:lebensmittel:<uuid>", "daten" der ganze Eintrag.
    // Gelöschtes bleibt als Zeile stehen, damit andere Geräte davon erfahren.
    app.save(new Collection({
        type: "base",
        name: "eintraege",
        fields: [
            { name: "schluessel", type: "text", required: true, max: 1000, presentable: true },
            { name: "daten", type: "json", maxSize: 2000000 },
            { name: "position", type: "number" },
            { name: "geloescht", type: "bool" },
            { name: "nummer", type: "number", required: true, onlyInt: true },
            { name: "stand", type: "text", required: true, max: 40 },
            owner,
        ],
        indexes: [
            "CREATE UNIQUE INDEX idx_eintraege_schluessel ON eintraege (nutzer, schluessel)",
            "CREATE UNIQUE INDEX idx_eintraege_nummer ON eintraege (nutzer, nummer)",
        ],
    }))

    // Die Historie: jede Änderung, fortlaufend nummeriert. Hier wird nur angehängt.
    app.save(new Collection({
        type: "base",
        name: "verlauf",
        fields: [
            { name: "nummer", type: "number", required: true, onlyInt: true },
            { name: "wann", type: "date", required: true },
            { name: "geraet", type: "text", max: 100 },
            { name: "schluessel", type: "text", required: true, max: 1000, presentable: true },
            { name: "geloescht", type: "bool" },
            { name: "daten", type: "json", maxSize: 2000000 },
            { name: "position", type: "number" },
            owner,
        ],
        indexes: [
            "CREATE UNIQUE INDEX idx_verlauf_nummer ON verlauf (nutzer, nummer)",
            "CREATE INDEX idx_verlauf_schluessel ON verlauf (nutzer, schluessel)",
        ],
    }))

    // Bilder, auch hier bleibt jede Fassung. "nummer" gehört zum Verlauf.
    app.save(new Collection({
        type: "base",
        name: "bilder",
        fields: [
            { name: "name", type: "text", required: true, max: 200, presentable: true },
            { name: "datei", type: "file", required: true, maxSelect: 1, maxSize: 10000000, protected: true,
              mimeTypes: ["image/jpeg", "image/png", "image/webp", "image/gif"] },
            { name: "nummer", type: "number", required: true, onlyInt: true },
            owner,
        ],
        indexes: ["CREATE UNIQUE INDEX idx_bilder ON bilder (nutzer, name, nummer)"],
    }))

    // Nur zum Ansehen in der Verwaltung
    const view = (name, table, columns) => app.save(new Collection({
        type: "view",
        name: "ansicht_" + name,
        viewQuery: `SELECT id, nutzer, ${columns} FROM eintraege WHERE geloescht = FALSE AND schluessel LIKE 'v2:${table}:%'`,
    }))
    const text = (f) => `CAST(json_extract(daten, '$.${f}') AS TEXT) AS ${f}`
    const number = (f) => `CAST(json_extract(daten, '$.${f}') AS REAL) AS ${f}`
    const when = "CAST(datetime(json_extract(daten, '$.zeitstempel'), 'unixepoch') AS TEXT) AS zeit"
    view("lebensmittel", "lebensmittel", [text("name"), number("kcal_je_100g"), number("eiweiss_g_je_100g"), text("barcode")].join(", "))
    view("essen", "essen", [when, text("name"), number("kcal"), number("eiweiss_g")].join(", "))
    view("gewicht", "gewicht", [when, number("waage_kg")].join(", "))

    const s = app.settings()
    s.meta.appName = "Tagwerk"
    s.trustedProxy.headers = ["X-Forwarded-For"]
    s.trustedProxy.useLeftmostIP = false
    s.rateLimits.enabled = true
    s.rateLimits.rules = [
        { label: "*:auth", audience: "", duration: 60, maxRequests: 10 },
        { label: "/api/tagwerk/konto", audience: "", duration: 600, maxRequests: 10 },
        { label: "/api/", audience: "", duration: 10, maxRequests: 600 },
    ]
    app.save(s)
}, () => {
    throw new Error("Diese Migration wird nicht zurückgenommen, sonst wären alle Daten weg.")
})
