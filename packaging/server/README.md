# Sync server

PocketBase from `thirdparty/pocketbase`, plus two folders of our own that it reads at startup:

- `pb_migrations`: the tables. `entries` holds the current state, `history` is the append-only log of every change.
- `pb_hooks`: sign-up with an invite code, sync, images

## Start

On the server, clone once with the submodule (`git clone --recurse-submodules …`), then:

    cd ~/tagwerk/packaging/server
    cp .env.example .env                        # and fill it in
    mkdir data && sudo chown 10001:10001 data   # first time only
    docker compose up -d --build

Anyone with the code can create an account in the app's settings. After that, email and password are enough.

## Make it reachable from the internet

Caddy runs on the server in the Docker network `caddynet`, where this container is called `tagwerk`. In the Caddyfile:

    tagwerk.heyn.dev {
        reverse_proxy tagwerk:8090
    }

## Dashboard

Set `TAGWERK_ADMIN_EMAIL` and `TAGWERK_ADMIN_PASSWORD` in `.env`. The server creates this admin at startup if there is none with
that email yet. Once it exists you can remove the password from `.env`. To reset a forgotten admin password:

    docker compose exec tagwerk /pb/pocketbase superuser upsert ich@heyn.dev 'A-LONG-PASSWORD'

Then open https://tagwerk.heyn.dev/_/ and sign in. There you can view the tables, delete accounts and reset forgotten passwords.
Entries and history are read-only there.

The dashboard is open to the internet and the admin can read everything, so use a long password that you use nowhere else.
Each address gets 10 sign-in attempts in 10 minutes. To allow only certain addresses, enter them in the dashboard's settings
as superuser IPs.

Lost your phone? Change the password, then every device has to sign in again.

## Update and back up

- Update on the server:

      cd ~/tagwerk && git pull && git submodule update --init
      cd packaging/server && docker compose up -d --build

- For a new PocketBase version, update the submodule first. Before version 1.0, read its CHANGELOG beforehand.
- The data is in `packaging/server/data`. Run `docker compose stop` before copying it, so the database is complete.
  Backups can be set up in the dashboard under Settings > Backups. Keep a copy somewhere else as well.
