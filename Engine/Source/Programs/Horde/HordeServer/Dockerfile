#
# NOTE: This Dockerfile must be built with the root directory as CWD.
#       In the Horde build script we stage the required files before running:
#
#         docker build -f Source/Programs/Horde/HordeServer/Dockerfile . 

ARG code_coverage="false"

FROM redis:7.2 AS redis

# Build image
FROM mcr.microsoft.com/dotnet/sdk:10.0 AS build-env
WORKDIR /app
# dotCover is pinned to the last release with the CLI that Scripts/test.sh uses (cover-dotnet, merge, report).
RUN DEBIAN_FRONTEND=noninteractive \
	apt-get -qq update && \
	apt-get -qq install curl zip && \
	dotnet tool install --global JetBrains.dotCover.CommandLineTools --version 2025.1.9 && \
	ln -s /root/.dotnet/tools/dotCover /usr/local/bin/dotnet-dotcover

COPY --from=redis /usr/local/bin/redis-server /usr/local/bin/redis-server

# Since the .deb does not install in this image, just download it and extract the static binary
RUN wget https://repo.mongodb.org/apt/debian/dists/bookworm/mongodb-org/7.0/main/binary-amd64/mongodb-org-server_7.0.4_amd64.deb && \
	dpkg -x mongodb-org-server_7.0.4_amd64.deb /tmp/mongodb && \
	cp /tmp/mongodb/usr/bin/mongod /usr/local/bin/mongod

# Copy build dependencies
COPY Directory.Packages.props Directory.Packages.props
COPY Engine/Binaries/DotNET/EpicGames.Perforce.Native/ Binaries/DotNET/EpicGames.Perforce.Native/
COPY Engine/Source/Programs/Shared/ ./Source/Programs/Shared/
COPY Engine/Source/Programs/Horde/.editorconfig Engine/Source/Programs/Horde/Directory.Build.props Engine/Source/Programs/Horde/FullAnalysis.globalconfig Source/Programs/Horde/
COPY Engine/Source/Programs/Horde/Plugins/ Source/Programs/Horde/Plugins/
COPY Engine/Source/Programs/Horde/HordeServer/ Source/Programs/Horde/HordeServer/
COPY Engine/Source/Programs/Horde/HordeServer.Shared/ Source/Programs/Horde/HordeServer.Shared/

# Restore all the C# projects
RUN dotnet restore Source/Programs/Horde/HordeServer/HordeServer.csproj

# Build the server
ARG msbuild_args
RUN dotnet publish Source/Programs/Horde/HordeServer/HordeServer.csproj -c Release -o out $msbuild_args

# Copy test dependencies
COPY Engine/Source/Programs/Horde/Drivers/JobDriver/ Source/Programs/Horde/Drivers/JobDriver/
COPY Engine/Source/Programs/Horde/HordeAgent/ Source/Programs/Horde/HordeAgent/
COPY Engine/Source/Programs/Horde/HordeServer.Tests/ Source/Programs/Horde/HordeServer.Tests/
COPY Engine/Source/Programs/Horde/HordeServer.Tests.Shared/ Source/Programs/Horde/HordeServer.Tests.Shared/
COPY Engine/Source/Programs/Horde/Scripts/test.sh Source/Programs/Horde/Scripts/test.sh

# Run tests. MongoDB uses this BuildKit tmpfs for its database and logs; nothing from the
# ephemeral test database is persisted into the build layer.
ARG code_coverage
RUN --mount=type=tmpfs,target=/tmp/mongodb,size=4294967296 \
	bash Source/Programs/Horde/Scripts/test.sh $msbuild_args

# Remove native libs not used on Linux x86_64
RUN rm -rf /app/out/runtimes/osx* && \
    rm -rf /app/out/runtimes/win* && \
    rm -rf /app/out/runtimes/linux-arm* && \
    rm -rf /app/out/runtimes/linux/native/libgrpc_csharp_ext.x86.so && \
    # Keep HordeServer.xml since the server serves it as Swagger API documentation
    find /app/out -maxdepth 1 -name '*.xml' ! -name 'HordeServer.xml' -delete


# Placeholder stage that's used to produce smaller output (only specific files from build-env stage is copied)
# To retrieve code coverage reports, docker buildx can be run with `--target build-env-output --output type=local,dest=docker-output`
FROM scratch AS build-env-output
# Provide at least one file that exists (/tmp/empty), so COPY operation won't fail
COPY --from=build-env /tmp/empty /tmp/dotcover-report/*.zip /

# Create the runtime image
FROM mcr.microsoft.com/dotnet/aspnet:10.0 AS runtime
WORKDIR /app
ENV ASPNETCORE_URLS=""
ENV ASPNETCORE_HTTP_PORTS=""
COPY --from=build-env /app/out .
ENTRYPOINT [ "dotnet", "HordeServer.dll" ]
