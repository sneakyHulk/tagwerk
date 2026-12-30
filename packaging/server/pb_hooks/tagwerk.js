// Shared code for tagwerk.pb.js. Writes use SQL because the first sync sends thousands of entries at once.
const PAGE = 1000            // entries per response and per request
const MAX_CHANGES = 1000000  // per account, so nobody can fill the disk
const MAX_IMAGES = 3000
const ID = /^v[1-9]\d{0,3}:[a-z]{1,40}(:[^\u0000-\u001f]{1,900})?$/
const IMAGE = /^[^./\\\u0000-\u001f][^/\\\u0000-\u001f]{0,190}$/

const newId = () => $security.randomStringWithAlphabet(15, "abcdefghijklmnopqrstuvwxyz0123456789")
// The random part keeps two states from ever sharing a name after a backup is restored
const newState = (number) => number + "-" + $security.randomString(10)

function lastNumber(tx, user) {
    const row = new DynamicModel({ n: 0 })
    tx.db().newQuery("SELECT COALESCE(MAX(number), 0) AS n FROM history WHERE user = {:user}").bind({ user }).one(row)
    return row.n
}

// Empty state: does not exist or is deleted
function currentState(tx, user, key) {
    const rows = arrayOf(new DynamicModel({ id: "", state: "", deleted: false }))
    tx.db().newQuery("SELECT id, state, deleted FROM entries WHERE user = {:user} AND key = {:key}").bind({ user, key }).all(rows)
    return rows.length ? { id: rows[0].id, state: rows[0].deleted ? "" : rows[0].state } : { id: "", state: "" }
}

// Appends a change to the history and sets the current state
function append(tx, user, number, id, device, change) {
    const state = newState(number)
    const both = { user, number, key: change.id, data: change.data, position: change.position, gone: change.gone }
    tx.db().newQuery(`INSERT INTO history (id, user, number, time, device, key, deleted, data, position)
        VALUES ({:id}, {:user}, {:number}, strftime('%Y-%m-%d %H:%M:%fZ'), {:device}, {:key}, {:gone}, {:data}, {:position})`)
        .bind({ ...both, id: newId(), device }).execute()
    if (id)
        tx.db().newQuery(`UPDATE entries SET number = {:number}, state = {:state}, deleted = {:gone}, data = {:data}, position = {:position}
            WHERE id = {:id}`).bind({ number, state, gone: change.gone, data: change.data, position: change.position, id }).execute()
    else
        tx.db().newQuery(`INSERT INTO entries (id, user, key, number, state, deleted, data, position)
            VALUES ({:id}, {:user}, {:key}, {:number}, {:state}, {:gone}, {:data}, {:position})`).bind({ ...both, state, id: newId() }).execute()
    return state
}

function changes(app, user, since) {
    let out = ""
    app.runInTransaction((tx) => {
        const last = lastNumber(tx, user)
        const all = since > last
        // Position and data as text, so the numbers stay exactly as they are
        const rows = arrayOf(new DynamicModel({ key: "", state: "", data: "", position: "", deleted: false, number: 0 }))
        tx.db().newQuery(`SELECT key, state, COALESCE(data, 'null') AS data, CAST(position AS TEXT) AS position, deleted, number FROM entries
            WHERE user = {:user} AND number > {:since} ORDER BY number LIMIT ${PAGE}`).bind({ user, since: all ? 0 : since }).all(rows)
        const list = rows.map((r) => `{"id":${JSON.stringify(r.key)},"state":${JSON.stringify(r.state)},"deleted":${r.deleted},` +
            `"position":${r.position || 0},"data":${r.deleted ? "null" : r.data || "null"}}`)
        const more = rows.length === PAGE
        out = `{"last":${more ? rows[rows.length - 1].number : last},"more":${more},"all":${all},"entries":[${list.join(",")}]}`
    })
    return out
}

// Returns the new states in the order of the entries, null: someone else was faster
function save(app, user, text) {
    let body
    try {
        body = JSON.parse(text)
    } catch (_) {
        throw new BadRequestError("Unreadable JSON.")
    }
    const list = body && body.entries
    if (!Array.isArray(list) || !list.length || list.length > PAGE) throw new BadRequestError("Entries are missing or there are too many.")
    const seen = {}
    const wanted = list.map((x) => {
        const gone = !!(x && x.deleted)
        if (!x || typeof x.id !== "string" || !ID.test(x.id) || seen["k" + x.id]) throw new BadRequestError("This id is not allowed.")
        seen["k" + x.id] = true
        const data = gone || x.data === undefined ? "null" : JSON.stringify(x.data)
        if (data.length > 2000000) throw new BadRequestError("An entry is too large.")
        return { id: x.id, known: String(x.state || ""), gone, data, position: Number.isFinite(x.position) ? x.position : 0 }
    })
    const device = String(body.device || "").slice(0, 100)
    let out = null
    app.runInTransaction((tx) => {
        const rows = wanted.map((x) => currentState(tx, user, x.id))
        if (rows.some((r, i) => r.state !== wanted[i].known)) return
        let number = lastNumber(tx, user)
        if (number + wanted.length > MAX_CHANGES) throw new ApiError(507, "This account is full.")
        out = wanted.map((x, i) => append(tx, user, ++number, rows[i].id, device, x))
    })
    return out
}

function image(app, user, name) {
    const list = app.findRecordsByFilter("images", "user = {:user} && name = {:name}", "-number", 1, 0, { user, name })
    return list.length ? list[0] : null
}

function saveImage(app, user, name, bytes, known, device) {
    if (!IMAGE.test(name)) throw new BadRequestError("This name is not allowed.")
    if (!bytes.length || bytes.length > 10000000) throw new BadRequestError("The image is empty or too large.")
    let state = ""
    app.runInTransaction((tx) => {
        const key = "image:" + name
        const row = currentState(tx, user, key)
        if (row.state !== String(known || "")) return
        const count = new DynamicModel({ n: 0 })
        tx.db().newQuery("SELECT COUNT(*) AS n FROM images WHERE user = {:user}").bind({ user }).one(count)
        const number = lastNumber(tx, user) + 1
        if (count.n >= MAX_IMAGES || number > MAX_CHANGES) throw new ApiError(507, "This account is full.")
        const r = new Record(tx.findCollectionByNameOrId("images"))
        r.set("user", user)
        r.set("name", name)
        r.set("number", number)
        r.set("file", $filesystem.fileFromBytes(bytes, "image"))
        tx.save(r)
        state = append(tx, user, number, row.id, String(device || "").slice(0, 100), { id: key, data: "null", position: 0, gone: false })
    })
    return state
}

module.exports = { changes, save, image, saveImage }
