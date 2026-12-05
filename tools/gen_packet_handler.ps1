# Regenerates src/java/CloudClientPacketHandler_bytes.h from the Java source.
#
# The packet tap (CloudClientPacketHandler) is cloned from SlinkyFX's Netty
# pipeline. JNI_Bridge.cpp defines it at runtime from these bytes, so the DLL
# never ships a separate jar and cannot collide with a real Slinky install.
#
# Requirements: a JDK 8 (or newer) `javac`, and the Netty classes on the
# compile classpath because the source imports io.netty.*.
#
# Typical use:
#   powershell -ExecutionPolicy Bypass -File tools\gen_packet_handler.ps1
#   powershell -ExecutionPolicy Bypass -File tools\gen_packet_handler.ps1 `
#       -Javac "C:\Program Files\BellSoft\LibericaJDK-8\bin\javac.exe" `
#       -Classpath "C:\path\to\netty-all-4.0.23.Final.jar"
#
# If -Classpath is omitted the script looks for netty-all in the standard
# .minecraft\libraries tree.

param(
    [string]$Javac = "",
    [string]$Classpath = "",
    [string]$Out = ""
)

$ErrorActionPreference = "Stop"

$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$javaDir = Join-Path $root "src\java"
$source = Join-Path $javaDir "CloudClientPacketHandler.java"
if (-not $Out) {
    $Out = Join-Path $javaDir "CloudClientPacketHandler_bytes.h"
}

if (-not (Test-Path $source)) {
    throw "No se encontro $source"
}

# --- javac -----------------------------------------------------------------
if (-not $Javac) {
    $candidates = @()
    if ($env:JAVA_HOME) { $candidates += (Join-Path $env:JAVA_HOME "bin\javac.exe") }
    $candidates += "C:\Program Files\BellSoft\LibericaJDK-8\bin\javac.exe"
    $candidates += "C:\Program Files\Java\jdk1.8.0_202\bin\javac.exe"
    $cmd = Get-Command javac.exe -ErrorAction SilentlyContinue
    if ($cmd) { $candidates += $cmd.Source }
    foreach ($c in $candidates) {
        if ($c -and (Test-Path $c)) { $Javac = $c; break }
    }
}
if (-not $Javac -or -not (Test-Path $Javac)) {
    throw "No se encontro javac. Pasa -Javac <ruta>."
}

# --- Netty classpath -------------------------------------------------------
if (-not $Classpath) {
    $bases = @()
    if ($env:APPDATA) { $bases += (Join-Path $env:APPDATA ".minecraft\libraries") }
    if ($env:USERPROFILE) { $bases += (Join-Path $env:USERPROFILE ".lunarclient\offline\multiver\libraries") }
    foreach ($b in $bases) {
        if (-not (Test-Path $b)) { continue }
        $jar = Get-ChildItem -Path $b -Recurse -Filter "netty-all-*.jar" -ErrorAction SilentlyContinue |
               Sort-Object LastWriteTime -Descending |
               Select-Object -First 1
        if ($jar) { $Classpath = $jar.FullName; break }
    }
}
if (-not $Classpath) {
    throw "No se encontro netty-all-*.jar. Pasa -Classpath <jar de Netty 4.0.x>."
}

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("cloudclient_pkt_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    & $Javac -source 8 -target 8 -classpath $Classpath -d $tmp $source
    if ($LASTEXITCODE -ne 0) {
        throw "javac fallo (exit $LASTEXITCODE)."
    }

    $outerPath = Join-Path $tmp "CloudClientPacketHandler.class"
    $entryPath = Join-Path $tmp "CloudClientPacketHandler`$Entry.class"
    if (-not (Test-Path $outerPath)) { throw "No se genero CloudClientPacketHandler.class" }
    if (-not (Test-Path $entryPath)) { throw "No se genero CloudClientPacketHandler`$Entry.class" }

    function Write-Array([System.Text.StringBuilder]$sb, [string]$name, [byte[]]$bytes) {
        [void]$sb.AppendLine("static const unsigned char $name[] = {")
        for ($i = 0; $i -lt $bytes.Length; $i += 12) {
            $end = [Math]::Min($i + 11, $bytes.Length - 1)
            $line = "  "
            for ($j = $i; $j -le $end; $j++) {
                $line += ("0x{0:x2}, " -f $bytes[$j])
            }
            [void]$sb.AppendLine($line.TrimEnd())
        }
        [void]$sb.AppendLine("};")
        [void]$sb.AppendLine("static const unsigned int ${name}Size = $($bytes.Length);")
        [void]$sb.AppendLine("")
    }

    $outer = [System.IO.File]::ReadAllBytes($outerPath)
    $entry = [System.IO.File]::ReadAllBytes($entryPath)

    $sb = [System.Text.StringBuilder]::new()
    [void]$sb.AppendLine("// Auto-generated from CloudClientPacketHandler.java. Do not edit by hand.")
    [void]$sb.AppendLine("// Regenerate with tools/gen_packet_handler.ps1 after changing the Java source.")
    [void]$sb.AppendLine("#pragma once")
    [void]$sb.AppendLine("")
    Write-Array $sb "kCloudClientPacketHandler" $outer
    Write-Array $sb "kCloudClientPacketHandlerEntry" $entry

    [System.IO.File]::WriteAllText($Out, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
    Write-Output "OK -> $Out (outer=$($outer.Length) B, entry=$($entry.Length) B)"
}
finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}