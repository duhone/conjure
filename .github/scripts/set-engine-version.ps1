param(
	[Parameter(Mandatory)][string]$Tag,
	[string]$File = "version.cmake"
)

# Accepts v0.25.0 or 0.25.0 and writes it into the CR_ENGINE_VERSION_* variables.
if ($Tag -notmatch '^v?(\d+)\.(\d+)\.(\d+)$') { throw "Release tag '$Tag' must look like v1.2.3" }
$major = [int]$Matches[1]; $minor = [int]$Matches[2]; $patch = [int]$Matches[3]

# The version is packed into 32 bits: 5 bits major, 8 bits minor, 19 bits patch.
if ($major -gt 31 -or $minor -gt 255 -or $patch -gt 524287) { throw "Version $major.$minor.$patch exceeds the packed version limits (31.255.524287)" }

$text = Get-Content $File -Raw
foreach ($entry in @(@("MAJOR", $major), @("MINOR", $minor), @("PATCH", $patch))) {
	$pattern = "set\(CR_ENGINE_VERSION_$($entry[0])\s+\d+\)"
	if ($text -notmatch $pattern) { throw "CR_ENGINE_VERSION_$($entry[0]) not found in $File" }
	$text = $text -replace $pattern, "set(CR_ENGINE_VERSION_$($entry[0]) $($entry[1]))"
}
Set-Content $File $text -NoNewline
Write-Host "Set engine version to $major.$minor.$patch in $File"
