param([Parameter(Mandatory)]$Textures,[Parameter(Mandatory)]$Scratch)
$ErrorActionPreference='Stop'
$gl='engine/src/Layers/xrRenderGL'
$source=Get-Content "$gl/glTexture.cpp" -Raw
$first=$source.IndexOf("enum class FastDxtKind")
$last=$source.IndexOf("class ScopedTextureUnpackAlignment",$first)
[IO.File]::WriteAllText("$Scratch/olr_dxt.inc",$source.Substring($first,$last-$first))
g++ -std=c++17 -O2 -Iengine/Externals/gli -Iengine/Externals/gli/external "-I$gl" "-I$Scratch" tests/olr_dds.cpp -o "$Scratch/dds.exe"
if($LASTEXITCODE){throw "DDS compilation failed"}
& "$Scratch/dds.exe" $Textures
if($LASTEXITCODE){throw "DDS validation failed"}
