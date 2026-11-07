param([switch]$Execute)
$ErrorActionPreference = 'Stop'
$taskRoot = 'D:\project\RD_EDA_minimal'
$taskInventoryPath = Join-Path $taskRoot 'build\campaign\derived-csv-retention-inventory-20261105.json'
$taskOutputPath = Join-Path $taskRoot 'build\campaign\derived-csv-retention-completed-20261105.json'
$taskAllowed = @(
 'build/eval/direct-native-coordinate-full1b/0001-r01.csv',
 'build/eval/q64-native-U500M/0001-r01.csv',
 'build/benchmarks/dc-u100m-single-v1/variants/C/0001-r01.csv',
 'build/benchmarks/pr-u100m-single-v1/variants/P/0001-r01.csv',
 'build/benchmarks/pr-u100m-single-v1/variants/R/0001-r01.csv',
 'build/eval/lut-direct-request100m-five/0001-r01.csv',
 'build/benchmarks/fit-u100m-single-v1/variants/FIT/0001-r01.csv',
 'build/eval/frozen-mechanism-full100m/0001-r01.csv',
 'build/eval/q64-native-mechanism-full100m/0001-r01.csv'
)
$taskInventory = Get-Content -Raw -LiteralPath $taskInventoryPath | ConvertFrom-Json
$taskEntries = @($taskInventory.entries | Where-Object eligible_for_root_cleanup)
if ($taskEntries.Count -ne 9 -or (Test-Path -LiteralPath $taskOutputPath)) { throw 'Unexpected selection or existing receipt' }
function Confirm-TaskEntry($entry) {
 if ($entry.path -notin $taskAllowed -or -not $entry.closed_stat_matches -or -not $entry.strict_run_passed) { throw 'Entry not independently registered' }
 $taskPath = [System.IO.Path]::GetFullPath((Join-Path $taskRoot $entry.path))
 if (-not $taskPath.StartsWith($taskRoot + '\build\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Outside derived build directory' }
 $taskFile = Get-Item -LiteralPath $taskPath -Force
 if ($taskFile.PSIsContainer -or $taskFile.FullName -ne $taskPath -or $taskFile.Length -ne $entry.current_stat.size) { throw 'Target path/type/size changed' }
 $taskTicks = [long]([decimal]$entry.current_stat.mtime_ns / 100) + [DateTime]::UnixEpoch.Ticks
 if ($taskFile.LastWriteTimeUtc.Ticks -ne $taskTicks) { throw 'Target modification time changed' }
 $taskWalk = $taskFile
 while ($null -ne $taskWalk -and $taskWalk.FullName.StartsWith($taskRoot, [StringComparison]::OrdinalIgnoreCase)) {
  if ($taskWalk.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Reparse point in target ancestry' }
  $taskWalk = if ($taskWalk.PSIsContainer) { $taskWalk.Parent } else { $taskWalk.Directory }
 }
 return $taskPath
}
$taskValidated = @($taskEntries | ForEach-Object { Confirm-TaskEntry $_ })
$taskEvidence = @{}
foreach ($taskEntry in $taskEntries) {
 foreach ($taskItem in $taskEntry.evidence) {
  $taskMetadata = Join-Path $taskRoot $taskItem.path
  $taskHash = (Get-FileHash -LiteralPath $taskMetadata -Algorithm SHA256).Hash.ToLowerInvariant()
  if ($taskHash -ne $taskItem.sha256) { throw 'Closed evidence changed' }
  $taskEvidence[$taskItem.path] = $taskHash
 }
}
if (-not $Execute) {
 [pscustomobject]@{status='preflight_passed'; paths=$taskValidated; bytes=($taskEntries.current_stat.size | Measure-Object -Sum).Sum; deletion_executed=$false} | ConvertTo-Json -Depth 5
 exit 0
}
$taskReceipt = [ordered]@{
 schema='derived-csv-retention-completed-v1'; status='executing'; started_utc=[DateTime]::UtcNow.ToString('o');
 authorization='User explicitly requested cleanup of accumulated historical CSV results after confirming manual removal of old L120-FIT duplicate.';
 inventory=$taskInventoryPath; inventory_sha256=(Get-FileHash -LiteralPath $taskInventoryPath -Algorithm SHA256).Hash.ToLowerInvariant();
 free_bytes_before=(Get-PSDrive -Name D).Free; evidence=$taskEvidence; removed=@();
 preserved='Original data, current inputs, W U100/U500/C1B/M100 full outputs, every ZIP, source, score, log and metadata; external patent experiment untouched.'
}
$taskReceipt | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $taskOutputPath -Encoding utf8
try {
 foreach ($taskEntry in $taskEntries) {
  $taskPath = Confirm-TaskEntry $taskEntry
  Remove-Item -LiteralPath $taskPath
  if (Test-Path -LiteralPath $taskPath) { throw 'File still present after removal' }
  $taskReceipt.removed += [ordered]@{path=$taskPath; bytes=$taskEntry.current_stat.size; historical_sha256=$taskEntry.historical_identity.sha256; raw_retained=$false; historical_evidence_retained=$true; full_payload_rehashed=$false}
  $taskReceipt | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $taskOutputPath -Encoding utf8
 }
 $taskReceipt.status='completed'
} catch {
 $taskReceipt.status='partial_or_failed'; $taskReceipt.error=$_.Exception.Message; throw
} finally {
 $taskReceipt.finished_utc=[DateTime]::UtcNow.ToString('o')
 $taskReceipt.free_bytes_after=(Get-PSDrive -Name D).Free
 $taskReceipt | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $taskOutputPath -Encoding utf8
}
[pscustomobject]@{status=$taskReceipt.status; files=$taskReceipt.removed.Count; removed_bytes=($taskReceipt.removed.bytes | Measure-Object -Sum).Sum; free_bytes=$taskReceipt.free_bytes_after; receipt=$taskOutputPath} | ConvertTo-Json
