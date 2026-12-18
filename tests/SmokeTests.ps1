param(
	[Parameter(Mandatory = $true)][string]$Executable
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$fixture = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\maps\test_map.vmf')).Path
$root = Join-Path ([IO.Path]::GetTempPath()) ('VMFOptimizer-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null

function Invoke-Optimizer([string[]]$Arguments, [bool]$ShouldSucceed) {
	$previous = $ErrorActionPreference
	$ErrorActionPreference = 'Continue'
	try {
		& $exe @Arguments 2>$null | Out-Null
		$code = $LASTEXITCODE
	} finally { $ErrorActionPreference = $previous }
	if (($code -eq 0) -ne $ShouldSucceed) {
		throw "Unexpected exit code $code for: $($Arguments -join ' ')"
	}
}
function Assert-True([bool]$Condition, [string]$Message) {
	if (-not $Condition) { throw $Message }
	Write-Host "PASS $Message"
}

try {
	$unicodeDir = Join-Path $root ('map-' + [char]0x6f22 + [char]0x5b57)
	New-Item -ItemType Directory -Path $unicodeDir | Out-Null
	$inputMap = Join-Path $unicodeDir ('source-' + [char]0x00e9 + '.vmf')
	$output = Join-Path $unicodeDir 'result.vmf'
	Copy-Item -LiteralPath $fixture -Destination $inputMap
	$originalHash = (Get-FileHash -LiteralPath $inputMap).Hash
	Invoke-Optimizer @($inputMap, $output, '-threads', '1') $true
	Assert-True (Test-Path -LiteralPath $output) 'Unicode paths and output creation'
	Assert-True ((Get-FileHash -LiteralPath $inputMap).Hash -eq $originalHash) 'Source remains unchanged'
	$outputHash = (Get-FileHash -LiteralPath $output).Hash
	Invoke-Optimizer @($inputMap, $output) $false
	Assert-True ((Get-FileHash -LiteralPath $output).Hash -eq $outputHash) 'Existing output is protected'
	Invoke-Optimizer @($inputMap, $output, '--force', '-threads', '1') $true
	Assert-True ((Get-FileHash -LiteralPath $output).Hash -eq $outputHash) 'Explicit overwrite succeeds'
	Invoke-Optimizer @($inputMap, $inputMap, '--force') $false
	Assert-True ((Get-FileHash -LiteralPath $inputMap).Hash -eq $originalHash) 'Source cannot be overwritten'
	$link = Join-Path $unicodeDir 'source-link.vmf'
	New-Item -ItemType HardLink -Path $link -Target $inputMap | Out-Null
	Invoke-Optimizer @($inputMap, $link, '--force') $false
	Assert-True ((Get-FileHash -LiteralPath $inputMap).Hash -eq $originalHash) 'Hard-link alias is protected'
	$emptyMap = Join-Path $unicodeDir 'empty.vmf'
	New-Item -ItemType File -Path $emptyMap | Out-Null
	Invoke-Optimizer @($emptyMap, $output, '--force') $false
	Assert-True ((Get-FileHash -LiteralPath $output).Hash -eq $outputHash) 'Failed optimization preserves existing output'
	Invoke-Optimizer @($inputMap, (Join-Path $root 'missing\out.vmf')) $false
	Invoke-Optimizer @($inputMap, '-threads', '-1') $false
	Invoke-Optimizer @($inputMap, '--unknown') $false
	Write-Host 'PASS Invalid output and options return errors'
} finally {
	Remove-Item -LiteralPath $root -Recurse -Force
}
