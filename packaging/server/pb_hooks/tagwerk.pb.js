/// <reference path="../pb_data/types.d.ts" />
// The API for the app. Each handler runs in isolation, shared code is in tagwerk.js.

// Creates the admin from .env if there is none with this email yet. An existing one is left alone, so a password changed
// in the dashboard stays. A mistake here must not stop the sync, so it is only logged.
onBootstrap((e) => {
    e.next()
    const email = $os.getenv("TAGWERK_ADMIN_EMAIL").trim()
    const password = $os.getenv("TAGWERK_ADMIN_PASSWORD")
    if (!email || !password) return
    try {
        if (e.app.countRecords("_superusers", $dbx.hashExp({ email }))) return
        const admin = new Record(e.app.findCollectionByNameOrId("_superusers"))
        admin.setEmail(email)
        admin.setPassword(password)
        e.app.save(admin)
        console.log("Admin created: " + email)
    } catch (err) {
        console.error("Admin not created, check TAGWERK_ADMIN_EMAIL and TAGWERK_ADMIN_PASSWORD: " + err)
    }
})

routerAdd("GET", "/api/tagwerk/info", (e) => e.json(200, { app: "tagwerk", api: 1, code: !!$os.getenv("TAGWERK_INVITE_CODE") }))

// New account
routerAdd("POST", "/api/tagwerk/account", (e) => {
    const body = e.requestInfo().body
    const code = $os.getenv("TAGWERK_INVITE_CODE")
    if (code && !$security.equal(code, String(body.code || "").trim())) throw new ForbiddenError("The invite code is wrong.")
    const user = new Record(e.app.findCollectionByNameOrId("users"))
    user.setEmail(String(body.email || "").trim())
    user.setPassword(String(body.password || ""))
    e.app.save(user)
    return e.json(200, {})
}, $apis.bodyLimit(10000))

// Everything after number "since". "all": the server does not know this number, the device starts over.
routerAdd("GET", "/api/tagwerk/changes", (e) => {
    const text = require(`${__hooks}/tagwerk.js`).changes(e.app, e.auth.id, parseInt(e.request.url.query().get("since"), 10) || 0)
    return e.blob(200, "application/json", toBytes(text))
}, $apis.requireAuth("users"))

// All or nothing: if another device has changed one of the entries in the meantime, it returns 409 and saves nothing.
routerAdd("POST", "/api/tagwerk/changes", (e) => {
    const states = require(`${__hooks}/tagwerk.js`).save(e.app, e.auth.id, toString(e.request.body, 20000001))
    if (!states) throw new ApiError(409, "Another device was faster.")
    return e.json(200, { states })
}, $apis.requireAuth("users"), $apis.bodyLimit(20000000))

routerAdd("GET", "/api/tagwerk/images/{name}", (e) => {
    const image = require(`${__hooks}/tagwerk.js`).image(e.app, e.auth.id, e.request.pathValue("name"))
    if (!image) throw new NotFoundError()
    const files = e.app.newFilesystem()
    try {
        files.serve(e.response, e.request, image.baseFilesPath() + "/" + image.getString("file"), "image")
    } finally {
        files.close()
    }
}, $apis.requireAuth("users"))

routerAdd("PUT", "/api/tagwerk/images/{name}", (e) => {
    const state = require(`${__hooks}/tagwerk.js`).saveImage(e.app, e.auth.id, e.request.pathValue("name"), toBytes(e.request.body, 10000001),
                                                             e.request.header.get("X-State"), e.request.url.query().get("device"))
    if (!state) throw new ApiError(409, "Another device was faster.")
    return e.json(200, { state })
}, $apis.requireAuth("users"), $apis.bodyLimit(10000000))

// Nothing is edited by hand in the dashboard either, otherwise current state and history would no longer match.
onRecordCreateRequest(() => { throw new ForbiddenError("This table is read-only.") }, "entries", "history", "images")
onRecordUpdateRequest(() => { throw new ForbiddenError("This table is read-only.") }, "entries", "history", "images")
onRecordDeleteRequest(() => { throw new ForbiddenError("This table is read-only.") }, "entries", "history", "images")
