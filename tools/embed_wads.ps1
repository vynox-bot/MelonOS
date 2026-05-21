param(
    [string]$InputDir = "assets/wads",
    [string]$OutputFile = "build/embedded_wads.c"
)

$ErrorActionPreference = "Stop"

function Write-Array {
    param(
        [System.Text.StringBuilder]$Builder,
        [string]$VariableName,
        [byte[]]$Bytes
    )

    [void]$Builder.AppendLine("static const uint8_t ${VariableName}[] = {")
    if ($Bytes.Length -eq 0) {
        [void]$Builder.AppendLine("};")
        return
    }

    for ($offset = 0; $offset -lt $Bytes.Length; $offset += 12) {
        $line = "    "
        $count = [Math]::Min(12, $Bytes.Length - $offset)
        for ($i = 0; $i -lt $count; $i++) {
            if ($i -gt 0) { $line += ", " }
            $line += ("0x{0:X2}" -f $Bytes[$offset + $i])
        }
        if ($offset + $count -lt $Bytes.Length) { $line += "," }
        [void]$Builder.AppendLine($line)
    }
    [void]$Builder.AppendLine("};")
}

if (!(Test-Path $InputDir)) {
    New-Item -ItemType Directory -Path $InputDir | Out-Null
}

$files = @(Get-ChildItem -Path $InputDir -Filter *.wad -File | Sort-Object Name)
$builder = New-Object System.Text.StringBuilder

[void]$builder.AppendLine('#include <stdint.h>')
[void]$builder.AppendLine('#include "vfs.h"')
[void]$builder.AppendLine()

for ($index = 0; $index -lt $files.Count; $index++) {
    $bytes = [System.IO.File]::ReadAllBytes($files[$index].FullName)
    Write-Array -Builder $builder -VariableName ("g_embedded_wad_{0}" -f $index) -Bytes $bytes
    [void]$builder.AppendLine()
}

[void]$builder.AppendLine("void embedded_wads_seed(void)")
[void]$builder.AppendLine("{")
[void]$builder.AppendLine('    int wad_dir = vfs_find_dir("/wads");')
[void]$builder.AppendLine("    if (wad_dir < 0) return;")

for ($index = 0; $index -lt $files.Count; $index++) {
    $name = $files[$index].Name
    [void]$builder.AppendLine(('    vfs_create_file_bytes(wad_dir, "{0}", g_embedded_wad_{1}, sizeof(g_embedded_wad_{1}));' -f $name, $index))
}

[void]$builder.AppendLine("}")

[System.IO.File]::WriteAllText($OutputFile, $builder.ToString(), [System.Text.Encoding]::ASCII)