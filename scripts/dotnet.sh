#!/usr/bin/env bash
set -euo pipefail
project_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
export DOTNET_CLI_HOME="$project_root/work/dotnet-home"
export NUGET_PACKAGES="$project_root/work/nuget"
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
if [[ -x "$project_root/work/dotnet/dotnet" ]]; then
    export DOTNET_ROOT="$project_root/work/dotnet"
    exec "$DOTNET_ROOT/dotnet" "$@"
fi
exec dotnet "$@"
