# Lore server image pinned by digest (0.13.0, linux/amd64). Public, so an anonymous pull works.
ARG LORE_SERVER_IMAGE=ghcr.io/epicgames/lore/loreserver:0.13.0@sha256:84d85123a5648d9727f151365146e00dbaf91028fa23c443a6040aeb9297716e

FROM ${LORE_SERVER_IMAGE} AS builder

# The Lore CLI is not committed here: start.sh/start.bat copy the staged Linux build into the build context
COPY lore /usr/local/bin/lore

# Start the server and seed the fixture repository into /data
COPY setup.sh /app/setup.sh
RUN sed -i 's/\r$//' /app/setup.sh && bash /app/setup.sh

# Copy only the seeded data to the final image (no CLI, no setup files)
FROM ${LORE_SERVER_IMAGE}
COPY --from=builder /data /data
COPY entrypoint.sh /app/entrypoint.sh
RUN sed -i 's/\r$//' /app/entrypoint.sh && chmod +x /app/entrypoint.sh
EXPOSE 41337/tcp 41337/udp 41339/tcp
ENTRYPOINT ["/app/entrypoint.sh"]
