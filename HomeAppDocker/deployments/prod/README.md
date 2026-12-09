# HomeApp – production

Everything the server needs is in this folder. The server has no source code, only this folder plus its own secrets.

## What's in the folder

| File | In git? | What it's for |
|---|---|---|
| `docker-compose.yml` | yes | The stack. GitHub Actions copies it to the server on every deploy. |
| `deploy.sh` | yes | Pulls the images and starts them. Also copied on every deploy. |
| `.env.example` → `.env` | example only | All settings: passwords, ports, Slack webhook, `IMAGE_TAG`. |
| `ssl/` | no | Certificates (`server-cert.pem`, `server-key.pem`, `ca-cert.pem`, `cacert.pem`, ...). |
| `initdb/` | no | Optional `.sql` / `.sql.gz` files. They're imported once, only into an empty database. |
| `backups/` | no | Mounted into MariaDB at `/backup`. |

## First-time setup on the server

```sh
mkdir -p /mnt/Docker/homeapp-prod && cd /mnt/Docker/homeapp-prod
# copy docker-compose.yml, deploy.sh and .env.example from this folder
cp .env.example .env         # fill in every blank
mkdir ssl                    # put the certificates in here
docker login ghcr.io         # once, with a GitHub token that has read:packages
./deploy.sh latest
```

Then set the `DEPLOY_PATH` repository secret to this folder. GitHub Actions deploys there from then on.

## Moving from the old server folder

The database, RabbitMQ and other data live in Docker volumes named `<project>_mariadb-data` and so on. Keep that prefix, or you'll start with an empty database.

1. Find the current prefix: `docker volume ls | grep mariadb-data` (e.g. `homeappdocker_mariadb-data` → `homeappdocker`).
2. Set up the new folder as above. In `.env`, set `COMPOSE_PROJECT_NAME` to that prefix and copy the values across from the old `.env`, plus `SLACK_WEBHOOK_ALERT_URL`.
3. Stop the old stack from its folder: `docker compose -f docker-compose.prod.yml down`. **Don't** add `-v`, because that deletes the data.
4. From the new folder, run `./deploy.sh latest`, then `./deploy.sh --status`.
5. Point the `DEPLOY_PATH` secret at the new folder. Once it's all working, delete the old folder.

## Everyday use

```sh
./deploy.sh --status    # which tag .env is on, and which images are running
./deploy.sh             # redeploy the current tag (e.g. after editing .env)
./deploy.sh 5cc788b     # deploy, or roll back to, a specific commit's images
```

Always use `./deploy.sh` rather than `docker compose up` directly. It pulls the images first, so you never end up on an old cached copy.
