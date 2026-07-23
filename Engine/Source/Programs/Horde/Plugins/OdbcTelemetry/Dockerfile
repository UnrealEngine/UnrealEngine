#
# ODBC driver artifact for the OdbcTelemetry plugin.
#
# Produces a standalone image (horde-server-odbc) containing only the Simba Spark ODBC driver
# under /opt/simba. It can be composed into the any other image via `COPY --from=horde-server-odbc`
# which also installs the shared unixODBC driver manager. Kept
# standalone so the vendor driver's download/extract concern lives with the plugin that needs it,
# without dragging any other image into it.
#

# =======================
# Build stage - download & extract the driver.
# =======================
FROM mcr.microsoft.com/dotnet/sdk:10.0 AS build-env
WORKDIR /app

RUN apt-get update && \
    apt-get install -y --no-install-recommends unzip wget && \
    rm -rf /var/lib/apt/lists/*

RUN wget https://databricks-bi-artifacts.s3.us-east-2.amazonaws.com/simbaspark-drivers/odbc/2.9.2/SimbaSparkODBC-2.9.2.1008-Debian-64bit.zip && \
    unzip SimbaSparkODBC-2.9.2.1008-Debian-64bit.zip && \
    dpkg -x SimbaSparkODBC-2.9.2.1008-Debian-64bit/simbaspark_2.9.2.1008-2_amd64.deb /tmp/simba && \
    mkdir -p /opt/simba/spark && \
    cp -r /tmp/simba/opt/simba/spark/* /opt/simba/spark/ && \
    rm -rf SimbaSparkODBC-2.9.2.1008-Debian-64bit.zip SimbaSparkODBC-2.9.2.1008-Debian-64bit /tmp/simba

# =======================
# Artifact image - just the extracted driver, to be consumed via COPY --from.
# =======================
FROM scratch AS runtime
COPY --from=build-env /opt/simba /opt/simba
