#!/usr/bin/env bash
set -euo pipefail
project_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$project_root"
bash scripts/dotnet.sh restore src/STranslate.Linux/STranslate.Linux.csproj --locked-mode -p:SelfContained=true
bash scripts/dotnet.sh publish src/STranslate.Linux/STranslate.Linux.csproj -c Release \
    --no-restore --self-contained true -p:DebugType=None -o .artifacts/linux-x64
cp LICENSE .artifacts/linux-x64/LICENSE
cp THIRD-PARTY-NOTICES.md .artifacts/linux-x64/THIRD-PARTY-NOTICES.md
cp docs/running.md .artifacts/linux-x64/README.md
cp work/nuget/microsoft.netcore.app.runtime.linux-x64/10.0.14/LICENSE.TXT .artifacts/linux-x64/DOTNET-LICENSE.TXT
cp work/nuget/microsoft.netcore.app.runtime.linux-x64/10.0.14/THIRD-PARTY-NOTICES.TXT .artifacts/linux-x64/DOTNET-THIRD-PARTY-NOTICES.TXT
mkdir -p .artifacts/linux-x64/licenses
cp licenses/avalonia.txt .artifacts/linux-x64/licenses/avalonia.txt
cp licenses/microcom.txt .artifacts/linux-x64/licenses/microcom.txt
cp licenses/tmds-dbus.txt .artifacts/linux-x64/licenses/tmds-dbus.txt
cp work/nuget/communitytoolkit.mvvm/8.4.2/License.md .artifacts/linux-x64/licenses/communitytoolkit.md
cp work/nuget/skiasharp.nativeassets.linux/2.88.9/LICENSE.txt .artifacts/linux-x64/licenses/skiasharp.txt
cp work/nuget/skiasharp.nativeassets.linux/2.88.9/THIRD-PARTY-NOTICES.txt .artifacts/linux-x64/licenses/skiasharp-notices.txt
cp work/nuget/harfbuzzsharp.nativeassets.linux/8.3.1.1/LICENSE.txt .artifacts/linux-x64/licenses/harfbuzzsharp.txt
cp work/nuget/harfbuzzsharp.nativeassets.linux/8.3.1.1/THIRD-PARTY-NOTICES.txt .artifacts/linux-x64/licenses/harfbuzzsharp-notices.txt
printf '运行包：%s/.artifacts/linux-x64/STranslate.Linux\n' "$project_root"
