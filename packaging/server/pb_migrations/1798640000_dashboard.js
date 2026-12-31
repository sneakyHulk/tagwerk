/// <reference path="../pb_data/types.d.ts" />
// The dashboard is reachable from the internet, so guessing the admin password is slowed down more than normal sign-in:
// 10 attempts per address in 10 minutes.
migrate((app) => {
    const s = app.settings()
    s.rateLimits.rules = [{ label: "_superusers:auth", audience: "", duration: 600, maxRequests: 10 }, ...s.rateLimits.rules.filter((r) => r.label !== "_superusers:auth")]
    app.save(s)
}, (app) => {
    const s = app.settings()
    s.rateLimits.rules = s.rateLimits.rules.filter((r) => r.label !== "_superusers:auth")
    app.save(s)
})
