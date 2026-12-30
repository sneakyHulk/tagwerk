/// <reference path="../pb_data/types.d.ts" />
// Die Schnittstelle für die App. Jede Funktion läuft für sich allein, Gemeinsames steht in tagwerk.js.

// Von außen, also über den Proxy, gibt es nur das, was die App braucht. Die Verwaltung (/_/) geht nur direkt auf dem
// Server oder über SSH.
routerUse((e) => {
    const path = e.request.url.path
    const proxied = e.request.header.get("X-Forwarded-For") || e.request.header.get("Forwarded") || e.request.header.get("Cf-Connecting-Ip")
    if (proxied && !path.startsWith("/api/tagwerk/") && !path.startsWith("/api/collections/users/"))
        throw new NotFoundError()
    return e.next()
})

routerAdd("GET", "/api/tagwerk/info", (e) => e.json(200, { app: "tagwerk", api: 1, code: !!$os.getenv("TAGWERK_EINLADUNG") }))

// Neues Konto
routerAdd("POST", "/api/tagwerk/konto", (e) => {
    const body = e.requestInfo().body
    const code = $os.getenv("TAGWERK_EINLADUNG")
    if (code && !$security.equal(code, String(body.code || "").trim())) throw new ForbiddenError("Der Einladungscode stimmt nicht.")
    const user = new Record(e.app.findCollectionByNameOrId("users"))
    user.setEmail(String(body.email || "").trim())
    user.setPassword(String(body.passwort || ""))
    e.app.save(user)
    return e.json(200, {})
}, $apis.bodyLimit(10000))

// Alles, was nach Nummer "seit" kam. "alles": Der Server kennt diese Nummer nicht, das Gerät fängt von vorn an.
routerAdd("GET", "/api/tagwerk/aenderungen", (e) => {
    const text = require(`${__hooks}/tagwerk.js`).changes(e.app, e.auth.id, parseInt(e.request.url.query().get("seit"), 10) || 0)
    return e.blob(200, "application/json", toBytes(text))
}, $apis.requireAuth("users"))

// Ganz oder gar nicht: Hat ein anderes Gerät einen der Einträge inzwischen geändert, kommt 409 und nichts wird gespeichert.
routerAdd("POST", "/api/tagwerk/aenderungen", (e) => {
    const states = require(`${__hooks}/tagwerk.js`).save(e.app, e.auth.id, toString(e.request.body, 20000001))
    if (!states) throw new ApiError(409, "Ein anderes Gerät war schneller.")
    return e.json(200, { staende: states })
}, $apis.requireAuth("users"), $apis.bodyLimit(20000000))

routerAdd("GET", "/api/tagwerk/bilder/{name}", (e) => {
    const image = require(`${__hooks}/tagwerk.js`).image(e.app, e.auth.id, e.request.pathValue("name"))
    if (!image) throw new NotFoundError()
    const files = e.app.newFilesystem()
    try {
        files.serve(e.response, e.request, image.baseFilesPath() + "/" + image.getString("datei"), "bild")
    } finally {
        files.close()
    }
}, $apis.requireAuth("users"))

routerAdd("PUT", "/api/tagwerk/bilder/{name}", (e) => {
    const state = require(`${__hooks}/tagwerk.js`).saveImage(e.app, e.auth.id, e.request.pathValue("name"), toBytes(e.request.body, 10000001),
                                                             e.request.header.get("X-Stand"), e.request.url.query().get("geraet"))
    if (!state) throw new ApiError(409, "Ein anderes Gerät war schneller.")
    return e.json(200, { stand: state })
}, $apis.requireAuth("users"), $apis.bodyLimit(10000000))

// Auch in der Verwaltung wird nichts von Hand geändert, sonst passen Stand und Historie nicht mehr zusammen.
onRecordCreateRequest(() => { throw new ForbiddenError("Diese Tabelle ist nur zum Lesen da.") }, "eintraege", "verlauf", "bilder")
onRecordUpdateRequest(() => { throw new ForbiddenError("Diese Tabelle ist nur zum Lesen da.") }, "eintraege", "verlauf", "bilder")
onRecordDeleteRequest(() => { throw new ForbiddenError("Diese Tabelle ist nur zum Lesen da.") }, "eintraege", "verlauf", "bilder")
