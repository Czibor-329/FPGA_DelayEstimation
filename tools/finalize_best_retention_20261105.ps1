param([switch]$Execute)
$ErrorActionPreference = 'Stop'
$taskRoot = 'D:\project\RD_EDA_minimal'
$taskFolder = Join-Path $taskRoot 'dist\candidates'
$taskKeepName = 'ring-l120-fit-winner-20261104.zip'
$taskBaseline = Join-Path $taskRoot 'dist\ring-corner12stream.zip'
$taskExpected = @(
 'ring-csv-fast-20261104.zip', 'ring-direct-20261104.zip',
 'ring-direct-fit-u50m-20261104.zip', 'ring-l120-fit-u50m-20261104.zip',
 'ring-l120-fit-winner-20261104.zip', 'ring-lazy120-csv-20261104.zip',
 'ring-pgo-control-20261104.zip', 'ring-position-csv-20261104.zip',
 'ring-prefetch32-csv-20261104.zip', 'ring-q64-pgo-20261104.zip',
 'ring-w-mmap-20261105.zip', 'ring-w-noinit-20261105.zip'
)
function Confirm-LocalFile([string]$taskPath) {
 $taskAbsolute = [IO.Path]::GetFullPath($taskPath)
 if (-not $taskAbsolute.StartsWith($taskRoot + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Outside workspace' }
 $taskItem = Get-Item -LiteralPath $taskAbsolute -Force
 if ($taskItem.PSIsContainer -or $taskItem.FullName -ne $taskAbsolute) { throw 'Unexpected path or type' }
 $taskWalk = $taskItem
 while ($null -ne $taskWalk -and $taskWalk.FullName.StartsWith($taskRoot, [StringComparison]::OrdinalIgnoreCase)) {
  if ($taskWalk.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Reparse point in path' }
  $taskWalk = if ($taskWalk.PSIsContainer) { $taskWalk.Parent } else { $taskWalk.Directory }
 }
 return $taskItem
}
function Identity([string]$taskPath) {
 $taskItem = Confirm-LocalFile $taskPath
 return [ordered]@{path=$taskItem.FullName;bytes=$taskItem.Length;sha256=(Get-FileHash -LiteralPath $taskItem.FullName -Algorithm SHA256).Hash.ToLowerInvariant();mtime_ticks=$taskItem.LastWriteTimeUtc.Ticks}
}
function Write-Fresh([string]$taskPath, $taskValue) {
 if (Test-Path -LiteralPath $taskPath) { throw ('Record already exists: ' + $taskPath) }
 $taskValue | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath $taskPath -Encoding utf8
}
$taskActual = @(Get-ChildItem -LiteralPath $taskFolder -Filter '*.zip' -File)
if (@(Compare-Object ($taskExpected | Sort-Object) ($taskActual.Name | Sort-Object)).Count -ne 0) { throw 'Candidate inventory changed' }
$taskEntries = @()
foreach ($taskFile in $taskActual) {
 if ($taskFile.DirectoryName -ne $taskFolder) { throw 'Candidate outside exact folder' }
 $taskMetadataPath = [IO.Path]::ChangeExtension($taskFile.FullName, '.json')
 $taskMetadataIdentity = Identity $taskMetadataPath
 $taskMetadata = Get-Content -Raw -LiteralPath $taskMetadataPath | ConvertFrom-Json -AsHashtable
 $taskId = Identity $taskFile.FullName
 if ($taskId.bytes -ne $taskMetadata.bytes -or $taskId.sha256 -ne $taskMetadata.sha256) { throw 'ZIP identity differs from retained package record' }
 if (-not $taskMetadata.zip_limit_pass -or -not $taskMetadata.all_payload_bytes_and_crc_verified) { throw 'Closed packaging evidence missing' }
 $taskEntries += [ordered]@{identity=$taskId;package_metadata=$taskMetadataIdentity;raw_zip_retained=$true;action=$(if($taskFile.Name -eq $taskKeepName){'keep'}else{'remove_exact_single_file'});fresh_sha_verified=$true}
}
$taskBaselineId = Identity $taskBaseline
if ($taskBaselineId.bytes -ne 99188542 -or $taskBaselineId.sha256 -ne 'd3eb8cbc2e922d7e114227a7bdf5a50789294d830e3316b40954b51222de9fba') { throw 'Original baseline changed' }
$taskWinner = @($taskEntries | Where-Object action -eq 'keep')[0].identity
if ($taskWinner.sha256 -ne '539bef44635a246870a2f2abf0594d5f7ea30b4dfa4575203ae7427a8da71eb1') { throw 'Winner identity changed' }
$taskRecord = [ordered]@{
 schema='single-best-candidate-retention-final-v1';status='preflight_complete';recorded_utc=[DateTime]::UtcNow.ToString('o')
 authorization='User: 保留一个最优版本，不要再测了';final_winner_decision_complete=$true;winner='W'
 reason='W has complete U500M/M100M/C1B acceptance. Existing NOINIT U100M output is identical, with higher observed CPU; no additional runs are authorized.'
 no_new_tests_executed=$true;runtime_processes_observed_running=$false
 runtime_observation='Root read WSL process inventory: no estimator/evaluator/scorer; existing session 66438 reaped exit 0. No process termination was necessary.'
 original_baseline=$taskBaselineId;entries=$taskEntries;deletion_executed=$false
 scope='Only the eleven explicitly named nonwinning ZIPs directly under dist/candidates. Baseline, data, other reference archives, sources, assets, profiles, logs, scores and provenance remain.'
 tool_sha256=(Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash.ToLowerInvariant()
}
if (-not $Execute) { $taskRecord | ConvertTo-Json -Depth 10; exit 0 }
$taskPreflight = Join-Path $taskRoot 'build\campaign\single-best-zip-retention-final-preflight-20261105.json'
$taskReceipt = Join-Path $taskRoot 'build\campaign\single-best-zip-retention-final-completed-20261105.json'
if (Test-Path -LiteralPath $taskReceipt) { throw 'Completion receipt already exists' }
Write-Fresh $taskPreflight $taskRecord
$taskRemovedBytes = [long]0
foreach ($taskEntry in $taskEntries) {
 if ($taskEntry.action -ne 'remove_exact_single_file') { continue }
 $taskPath = [IO.Path]::GetFullPath($taskEntry.identity.path)
 if ([IO.Path]::GetDirectoryName($taskPath) -ne $taskFolder -or [IO.Path]::GetFileName($taskPath) -eq $taskKeepName) { throw 'Unexpected deletion target' }
 $taskNow = Confirm-LocalFile $taskPath
 if ($taskNow.Length -ne $taskEntry.identity.bytes -or $taskNow.LastWriteTimeUtc.Ticks -ne $taskEntry.identity.mtime_ticks) { throw 'Candidate changed since hash' }
 Remove-Item -LiteralPath $taskPath
 if (Test-Path -LiteralPath $taskPath) { throw 'ZIP still exists' }
 $taskEntry.raw_zip_retained = $false
 $taskRemovedBytes += $taskEntry.identity.bytes
}
$taskRemaining = @(Get-ChildItem -LiteralPath $taskFolder -Filter '*.zip' -File)
if ($taskRemaining.Count -ne 1 -or $taskRemaining[0].Name -ne $taskKeepName) { throw 'Expected exactly one candidate ZIP' }
foreach ($taskProtected in @($taskWinner, $taskBaselineId)) {
 $taskNow = Confirm-LocalFile $taskProtected.path
 if ($taskNow.Length -ne $taskProtected.bytes -or $taskNow.LastWriteTimeUtc.Ticks -ne $taskProtected.mtime_ticks) { throw 'Protected archive changed' }
}
$taskRecord.status='completed'; $taskRecord.deletion_executed=$true
$taskRecord.completed_utc=[DateTime]::UtcNow.ToString('o')
$taskRecord['removed_zip_count']=11; $taskRecord['removed_bytes']=$taskRemovedBytes
$taskRecord['preflight']=Identity $taskPreflight
Write-Fresh $taskReceipt $taskRecord
$taskPolicyPath=Join-Path $taskRoot 'build\campaign\local-1b-estimates-20261105\policy-and-W-estimates.json'
$taskPolicy=Get-Content -Raw -LiteralPath $taskPolicyPath | ConvertFrom-Json -AsHashtable
$taskManifest=[ordered]@{
 schema='current-best-submission-v1';status='frozen_user_stopped_testing';recorded_utc=[DateTime]::UtcNow.ToString('o')
 code='W';package=$taskWinner;original_baseline=$taskBaselineId
 candidate_directory_zip_count=1;tests_running=$false;automatic_resume=$false
 measured=[ordered]@{
  U100M=@{accuracy=99.37269764894044;cpu_s=10.194247;summary='build/eval/l120-fit-winner-U100M/summary.json'}
  U500M=@{accuracy=99.37267181687682;cpu_s=32.666632;summary='build/eval/l120-fit-winner-U500M/summary.json'}
  M100M=@{accuracy=98.79422459833495;cpu_s=8.796683;summary='build/eval/l120-fit-winner-mechanism-full100m/summary.json'}
  C1B=@{accuracy=98.5784914104174;cpu_s=44.440724;summary='build/eval/l120-fit-winner-coordinate-full1b/summary.json'}
 }
 resource_evidence=@{zip_limit_bytes=104857600;zip_bytes=99981126;peak_rss_bytes=1829527552;sampled_threads=1;new_resource_tests_executed=$false}
 local_estimated_1b_from_U500M=@{cpu_s=60.599960767;time_score=96.63333551294444;composite_if_consistency_100=98.99313778044312;source=Identity $taskPolicyPath}
 original_baseline_U100M_comparison=@{
  accuracy_before=99.36272628799829;accuracy_after=99.37269764894044
  actual_cpu_before_s=11.077667;actual_cpu_after_s=10.194247
  estimated_1b_time_score_before=96.34761958205556;estimated_1b_time_score_after=96.65390787444444
  estimated_composite_if_consistency_100_before=98.94232396770698;estimated_composite_if_consistency_100_after=98.99624430031903
  evidence='build/campaign/original-baseline-comparison-20261105.json'
  clarification='build/campaign/original-baseline-comparison-20261105.clarification.json'
 }
 selection_note='Best among completed local candidates according to existing single-run observations. NOINIT has identical U100M output and CPU 10.907249 s versus W 10.194247 s; no promotion. Historical observations are not a controlled simultaneous A/B.'
 acceptance='build/release/l120-fit-winner-campaign-final-v1/report.json'
 provenance='build/release-provenance/l120-fit-winner/'
 retention_receipt=Identity $taskReceipt
 noinit_output_retention='build/campaign/w-noinit-U100M-canonical-retention-completed-v1.json'
 limitations=@('New uniform1B not fully evaluated; U500M is the completed comprehensive local acceptance.', 'Estimated time/composite scores are not platform results. Composite assumes consistency score 100, which single runs do not establish.', 'Original delivered binary full-C1B accuracy and time were not measured; the historical DIRECT C1B comparison is a conditional proxy.', 'Original goal is paused by user, not achieved; no further testing or automatic continuation.')
}
Write-Fresh (Join-Path $taskRoot 'dist\current-best.json') $taskManifest
$taskStatePath=Join-Path $taskRoot 'build\campaign\state.json'
$taskStateBackup=Join-Path $taskRoot 'build\campaign\state-before-user-stop-20261105.json'
if (Test-Path -LiteralPath $taskStateBackup) { throw 'State backup exists' }
Copy-Item -LiteralPath $taskStatePath -Destination $taskStateBackup
$taskState=Get-Content -Raw -LiteralPath $taskStatePath | ConvertFrom-Json -AsHashtable
$taskState.stage='Paused by explicit user instruction: keep one best W version; no further testing.'
$taskState.active_root_session=$null
$taskState.next_steps=@()
$taskState.waiting_for_user='No required response. Testing stopped; no automatic resume.'
$taskState.resumed_original_objective.status='paused_user_request'
$taskState.resumed_original_objective.overall_target_complete=$false
$taskState['user_stop']=@{instruction='保留一个最优版本，不要再测了';recorded_utc=[DateTime]::UtcNow.ToString('o');runtime_sessions_running=$false;manifest='dist/current-best.json';previous_state=Identity $taskStateBackup}
$taskState['candidate_zip_retention_current']=@{only_candidate='dist/candidates/ring-l120-fit-winner-20261104.zip';original_baseline_retained=$true;receipt='build/campaign/single-best-zip-retention-final-completed-20261105.json'}
$taskState['noinit_final_disposition']=@{status='not_promoted_testing_stopped';summary='build/eval/w-noinit-U100M-v1/summary.json';cpu_s=10.907249;accuracy=99.37269764894044;output_retained=$false;canonical='build/eval/l120-fit-winner-U100M/0001-r01.csv'}
$taskState.latest_state_update=@{at_utc=[DateTime]::UtcNow.ToString('o');by='root';scope='User stop, one retained candidate W, original baseline retained, no further tests';previous_state=Identity $taskStateBackup}
$taskState | ConvertTo-Json -Depth 50 | Set-Content -LiteralPath $taskStatePath -Encoding utf8
[pscustomobject]@{status='completed';winner=$taskWinner.path;removed_zip_count=11;removed_zip_bytes=$taskRemovedBytes;baseline_retained=$true;tests_started=0;manifest='dist/current-best.json'} | ConvertTo-Json
