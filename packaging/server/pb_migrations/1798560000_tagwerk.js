/// <reference path="../pb_data/types.d.ts" />
// Creates all tables on first start. Later changes go into a new file, this one stays as it is.
migrate((app) => {
    // Accounts: PocketBase already handles sign-in, password changes and token renewal.
    // New accounts are only created through /api/tagwerk/account, which checks the invite code.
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
    users.authAlert.enabled = false // needs a mail server
    users.authToken.duration = 90 * 86400 // the app keeps renewing it
    app.save(users)

    // All rules stay empty (null): devices only reach these tables through pb_hooks/tagwerk.pb.js.
    const owner = { name: "user", type: "relation", required: true, collectionId: users.id, maxSelect: 1, cascadeDelete: true }

    // The current state. "key" is for example "v2:lebensmittel:<uuid>", "data" the whole entry.
    // Deleted entries stay as rows so that other devices learn about them.
    app.save(new Collection({
        type: "base",
        name: "entries",
        fields: [
            { name: "key", type: "text", required: true, max: 1000, presentable: true },
            { name: "data", type: "json", maxSize: 2000000 },
            { name: "position", type: "number" },
            { name: "deleted", type: "bool" },
            { name: "number", type: "number", required: true, onlyInt: true },
            { name: "state", type: "text", required: true, max: 40 },
            owner,
        ],
        indexes: [
            "CREATE UNIQUE INDEX idx_entries_key ON entries (user, key)",
            "CREATE UNIQUE INDEX idx_entries_number ON entries (user, number)",
        ],
    }))

    // The history: every change, numbered consecutively. Append-only.
    app.save(new Collection({
        type: "base",
        name: "history",
        fields: [
            { name: "number", type: "number", required: true, onlyInt: true },
            { name: "time", type: "date", required: true },
            { name: "device", type: "text", max: 100 },
            { name: "key", type: "text", required: true, max: 1000, presentable: true },
            { name: "deleted", type: "bool" },
            { name: "data", type: "json", maxSize: 2000000 },
            { name: "position", type: "number" },
            owner,
        ],
        indexes: [
            "CREATE UNIQUE INDEX idx_history_number ON history (user, number)",
            "CREATE INDEX idx_history_key ON history (user, key)",
        ],
    }))

    // Images, every version is kept here too. "number" refers to the history.
    app.save(new Collection({
        type: "base",
        name: "images",
        fields: [
            { name: "name", type: "text", required: true, max: 200, presentable: true },
            { name: "file", type: "file", required: true, maxSelect: 1, maxSize: 10000000, protected: true,
              mimeTypes: ["image/jpeg", "image/png", "image/webp", "image/gif"] },
            { name: "number", type: "number", required: true, onlyInt: true },
            owner,
        ],
        indexes: ["CREATE UNIQUE INDEX idx_images ON images (user, name, number)"],
    }))

    // Only for viewing in the dashboard
    const view = (name, table, columns) => app.save(new Collection({
        type: "view",
        name: "view_" + name,
        viewQuery: `SELECT id, user, ${columns} FROM entries WHERE deleted = FALSE AND key LIKE 'v2:${table}:%'`,
    }))
    const text = (f, as = f) => `CAST(json_extract(data, '$.${f}') AS TEXT) AS ${as}`
    const number = (f, as = f) => `CAST(json_extract(data, '$.${f}') AS REAL) AS ${as}`
    const when = "CAST(datetime(json_extract(data, '$.zeitstempel'), 'unixepoch') AS TEXT) AS time"
    view("foods", "lebensmittel", [text("name"), number("kcal_je_100g", "kcal_per_100g"), number("eiweiss_g_je_100g", "protein_g_per_100g"), text("barcode")].join(", "))
    view("meals", "essen", [when, text("name"), number("kcal"), number("eiweiss_g", "protein_g")].join(", "))
    view("weight", "gewicht", [when, number("waage_kg", "scale_kg")].join(", "))

    const s = app.settings()
    s.meta.appName = "Tagwerk"
    s.trustedProxy.headers = ["X-Forwarded-For"]
    s.trustedProxy.useLeftmostIP = false
    s.rateLimits.enabled = true
    s.rateLimits.rules = [
        { label: "*:auth", audience: "", duration: 60, maxRequests: 10 },
        { label: "/api/tagwerk/account", audience: "", duration: 600, maxRequests: 10 },
        { label: "/api/", audience: "", duration: 10, maxRequests: 600 },
    ]
    app.save(s)
}, () => {
    throw new Error("This migration is not reverted, all data would be lost.")
})
