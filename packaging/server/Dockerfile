# Baut PocketBase aus thirdparty/pocketbase. Im fertigen Container ist nur das Programm mit unseren beiden Ordnern.
FROM golang:1.27-alpine AS bau
WORKDIR /quelle
COPY --from=pocketbase . .
RUN --mount=type=cache,target=/go/pkg/mod --mount=type=cache,target=/root/.cache/go-build \
    CGO_ENABLED=0 go build -mod=readonly -trimpath \
    -ldflags "-s -w -X ganigeorgiev.com/pocketbase/pocketbase.Version=$(sed -n '1s/^## v//p' CHANGELOG.md)" \
    -o /pb/pocketbase ./examples/base \
    && mkdir /pb/pb_data

FROM scratch
COPY --from=bau /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/
COPY --from=bau /pb/pocketbase /pb/pocketbase
COPY --from=bau --chown=10001:10001 /pb/pb_data /pb/pb_data
COPY pb_migrations /pb/pb_migrations
COPY pb_hooks /pb/pb_hooks
USER 10001:10001
WORKDIR /pb
EXPOSE 8090
ENTRYPOINT ["/pb/pocketbase"]
CMD ["serve", "--http=0.0.0.0:8090", "--hooksWatch=false", "--automigrate=false"]
