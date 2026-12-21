# After assembleRelease, build the native Android regression probe from the repo root.
# Optional -SessionLog validates the actual game call on the stock OLR 2.5 FIXX 59 fixture.
param(
    [switch]$ReaderBounds,
    [switch]$PacketBounds,
    [switch]$SavedPackets,
    [string]$Output = "mtl-test",
    [string]$CoreDir = "$PSScriptRoot/../engine/bin/aarch64/Release",
    [string[]]$SessionLog = @()
)
$ErrorActionPreference = "Stop"
foreach ($path in $SessionLog) {
    $log = Get-Content -LiteralPath $path -Raw
    foreach ($pattern in @(
        '\[OLR-MTL\] source=lzo .*gamedata\.dbd96 .*offset=8 size_real=333879 size_compressed=25993 index_crc=69b1ebd2',
        '\[OLR-MTL\] before_crc pointer=0x([a-f0-9]+) pos=10 reader_length=333879 crc_begin=0x([a-f0-9]+) crc_end_exclusive=0x([a-f0-9]+)',
        '\[OLR-MTL\] crc32=69b1ebd2',
        '\[OLR-MTL\] loaded materials=58 pairs=1305'
    )) {
        if ($log -notmatch $pattern) { throw "$path missing $pattern" }
        if ($pattern.Contains("before_crc")) {
            $begin = [Convert]::ToUInt64($Matches[2], 16)
            if ([Convert]::ToUInt64($Matches[1], 16) -ne $begin + 10 -or
                [Convert]::ToUInt64($Matches[3], 16) -ne $begin + 333879) { throw "Wrong reader range in $path" }
        }
    }
    Write-Output "PASS $path"
}

$root = (Resolve-Path "$PSScriptRoot/..").Path
$source = if ($SavedPackets) { "saved_packets.cpp" } elseif ($PacketBounds) { "packet_bounds.cpp" } elseif ($ReaderBounds) { "reader_bounds.cpp" } else { "gamemtl_mapping.cpp" }
$ndk = "$env:ANDROID_HOME/ndk/27.0.12077973/toolchains/llvm/prebuilt/windows-x86_64"
& "$ndk/bin/clang++.exe" --target=aarch64-none-linux-android24 "--sysroot=$ndk/sysroot" -std=c++17 -O2 -g -DNDEBUG `
    -DANDROID -DXRAY_EXCEPTIONS=1 -fdelayed-template-parsing -Wno-attributes -Wno-inconsistent-missing-override `
    "-I$root/engine/src" "-I$root/engine/Externals/tracy/public" "-I$root/engine/sdk/include" `
    "-I$root/build-deps/sdl2-build/include" "-I$root/build-deps/sdl2-build/include/SDL2" `
    "-I$root/build-deps/sdl2-build/include-config-release/SDL2" "$PSScriptRoot/$source" `
    "-L$CoreDir" -lxrCore '-Wl,--allow-shlib-undefined' '-Wl,-z,max-page-size=16384' -o $Output
if ($LASTEXITCODE) { throw "Android probe compilation failed" }
