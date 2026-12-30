// Gemeinsames für tagwerk.pb.js. Geschrieben wird mit SQL, weil beim ersten Abgleich Tausende Einträge auf einmal kommen.
const PAGE = 1000            // so viele Einträge je Antwort und je Anfrage
const MAX_CHANGES = 1000000  // je Konto, damit niemand die Platte füllt
const MAX_IMAGES = 3000
const ID = /^v[1-9]\d{0,3}:[a-z]{1,40}(:[^\u0000-\u001f]{1,900})?$/
const IMAGE = /^[^./\\\u0000-\u001f][^/\\\u0000-\u001f]{0,190}$/

const newId = () => $security.randomStringWithAlphabet(15, "abcdefghijklmnopqrstuvwxyz0123456789")
// Zufällig dazu, damit nach dem Einspielen einer Sicherung nie zwei Stände gleich heißen
const newState = (number) => number + "-" + $security.randomString(10)

function lastNumber(tx, user) {
    const row = new DynamicModel({ n: 0 })
    tx.db().newQuery("SELECT COALESCE(MAX(nummer), 0) AS n FROM verlauf WHERE nutzer = {:user}").bind({ user }).one(row)
    return row.n
}

// state leer: gibt es nicht oder ist gelöscht
function currentState(tx, user, key) {
    const rows = arrayOf(new DynamicModel({ id: "", stand: "", geloescht: false }))
    tx.db().newQuery("SELECT id, stand, geloescht FROM eintraege WHERE nutzer = {:user} AND schluessel = {:key}").bind({ user, key }).all(rows)
    return rows.length ? { id: rows[0].id, state: rows[0].geloescht ? "" : rows[0].stand } : { id: "", state: "" }
}

// Hängt eine Änderung an die Historie an und setzt den heutigen Stand
function append(tx, user, number, id, device, change) {
    const state = newState(number)
    const both = { user, number, key: change.id, data: change.data, position: change.position, gone: change.gone }
    tx.db().newQuery(`INSERT INTO verlauf (id, nutzer, nummer, wann, geraet, schluessel, geloescht, daten, position)
        VALUES ({:id}, {:user}, {:number}, strftime('%Y-%m-%d %H:%M:%fZ'), {:device}, {:key}, {:gone}, {:data}, {:position})`)
        .bind({ ...both, id: newId(), device }).execute()
    if (id)
        tx.db().newQuery(`UPDATE eintraege SET nummer = {:number}, stand = {:state}, geloescht = {:gone}, daten = {:data}, position = {:position}
            WHERE id = {:id}`).bind({ number, state, gone: change.gone, data: change.data, position: change.position, id }).execute()
    else
        tx.db().newQuery(`INSERT INTO eintraege (id, nutzer, schluessel, nummer, stand, geloescht, daten, position)
            VALUES ({:id}, {:user}, {:key}, {:number}, {:state}, {:gone}, {:data}, {:position})`).bind({ ...both, state, id: newId() }).execute()
    return state
}

function changes(app, user, since) {
    let out = ""
    app.runInTransaction((tx) => {
        const last = lastNumber(tx, user)
        const all = since > last
        // Position und Daten als Text, so bleiben die Zahlen genau, wie sie sind
        const rows = arrayOf(new DynamicModel({ schluessel: "", stand: "", daten: "", position: "", geloescht: false, nummer: 0 }))
        tx.db().newQuery(`SELECT schluessel, stand, COALESCE(daten, 'null') AS daten, CAST(position AS TEXT) AS position, geloescht, nummer FROM eintraege
            WHERE nutzer = {:user} AND nummer > {:since} ORDER BY nummer LIMIT ${PAGE}`).bind({ user, since: all ? 0 : since }).all(rows)
        const list = rows.map((r) => `{"id":${JSON.stringify(r.schluessel)},"stand":${JSON.stringify(r.stand)},"geloescht":${r.geloescht},` +
            `"position":${r.position || 0},"daten":${r.geloescht ? "null" : r.daten || "null"}}`)
        const more = rows.length === PAGE
        out = `{"bis":${more ? rows[rows.length - 1].nummer : last},"weiter":${more},"alles":${all},"eintraege":[${list.join(",")}]}`
    })
    return out
}

// Liefert die neuen Stände in der Reihenfolge der Einträge, null: jemand war schneller
function save(app, user, text) {
    let body
    try {
        body = JSON.parse(text)
    } catch (_) {
        throw new BadRequestError("Kein lesbares JSON.")
    }
    const list = body && body.eintraege
    if (!Array.isArray(list) || !list.length || list.length > PAGE) throw new BadRequestError("Einträge fehlen oder es sind zu viele.")
    const seen = {}
    const wanted = list.map((x) => {
        const gone = !!(x && x.geloescht)
        if (!x || typeof x.id !== "string" || !ID.test(x.id) || seen["k" + x.id]) throw new BadRequestError("Diese Kennung geht nicht.")
        seen["k" + x.id] = true
        const data = gone || x.daten === undefined ? "null" : JSON.stringify(x.daten)
        if (data.length > 2000000) throw new BadRequestError("Ein Eintrag ist zu groß.")
        return { id: x.id, known: String(x.stand || ""), gone, data, position: Number.isFinite(x.position) ? x.position : 0 }
    })
    const device = String(body.geraet || "").slice(0, 100)
    let out = null
    app.runInTransaction((tx) => {
        const rows = wanted.map((x) => currentState(tx, user, x.id))
        if (rows.some((r, i) => r.state !== wanted[i].known)) return
        let number = lastNumber(tx, user)
        if (number + wanted.length > MAX_CHANGES) throw new ApiError(507, "Dieses Konto ist voll.")
        out = wanted.map((x, i) => append(tx, user, ++number, rows[i].id, device, x))
    })
    return out
}

function image(app, user, name) {
    const list = app.findRecordsByFilter("bilder", "nutzer = {:user} && name = {:name}", "-nummer", 1, 0, { user, name })
    return list.length ? list[0] : null
}

function saveImage(app, user, name, bytes, known, device) {
    if (!IMAGE.test(name)) throw new BadRequestError("Dieser Name geht nicht.")
    if (!bytes.length || bytes.length > 10000000) throw new BadRequestError("Das Bild ist leer oder zu groß.")
    let state = ""
    app.runInTransaction((tx) => {
        const key = "bild:" + name
        const row = currentState(tx, user, key)
        if (row.state !== String(known || "")) return
        const count = new DynamicModel({ n: 0 })
        tx.db().newQuery("SELECT COUNT(*) AS n FROM bilder WHERE nutzer = {:user}").bind({ user }).one(count)
        const number = lastNumber(tx, user) + 1
        if (count.n >= MAX_IMAGES || number > MAX_CHANGES) throw new ApiError(507, "Dieses Konto ist voll.")
        const r = new Record(tx.findCollectionByNameOrId("bilder"))
        r.set("nutzer", user)
        r.set("name", name)
        r.set("nummer", number)
        r.set("datei", $filesystem.fileFromBytes(bytes, "bild"))
        tx.save(r)
        state = append(tx, user, number, row.id, String(device || "").slice(0, 100), { id: key, data: "null", position: 0, gone: false })
    })
    return state
}

module.exports = { changes, save, image, saveImage }
