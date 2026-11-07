param([Parameter(Mandatory=$true)][string]$Preflight,[Parameter(Mandatory=$true)][string]$Receipt,[switch]$Execute)
$ErrorActionPreference='Stop'
$taskRoot='D:\project\RD_EDA_minimal'
function Task-Path([string]$value) {
 $taskRelative=$value.Replace('/mnt/d/project/RD_EDA_minimal/','').Replace('D:/project/RD_EDA_minimal/','')
 $taskAbsolute=[IO.Path]::GetFullPath((Join-Path $taskRoot $taskRelative))
 if (-not $taskAbsolute.StartsWith($taskRoot+'\build\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Path outside build workspace' }
 return $taskAbsolute
}
$taskPreflight=Task-Path $Preflight
$taskReceipt=Task-Path $Receipt
if (Test-Path -LiteralPath $taskReceipt) { throw 'Receipt exists' }
$taskRecord=Get-Content -Raw -LiteralPath $taskPreflight | ConvertFrom-Json -AsHashtable
if ($taskRecord.schema -ne 'canonical-output-retention-v1' -or $taskRecord.status -ne 'preflight_passed_pending_root_execution' -or -not $taskRecord.full_sha_equal -or -not $taskRecord.complete_scoring_succeeded) { throw 'Preflight not accepted' }
$taskTarget=Task-Path $taskRecord.removed_output.path
$taskKeep=Task-Path $taskRecord.canonical_output.path
if ($taskTarget -eq $taskKeep -or -not $taskTarget.EndsWith('\0001-r01.csv') -or -not $taskKeep.EndsWith('\0001-r01.csv')) { throw 'Unexpected output paths' }
function Confirm-TaskFile($taskPath,$taskIdentity,$taskStat) {
 $taskFile=Get-Item -LiteralPath $taskPath -Force
 if ($taskFile.FullName -ne $taskPath -or $taskFile.PSIsContainer -or $taskFile.Length -ne $taskIdentity.bytes -or $taskFile.Length -ne $taskStat.size) { throw 'File path/type/size changed' }
 $taskTicks=[long]([decimal]$taskStat.mtime_ns/100)+[DateTime]::UnixEpoch.Ticks
 if ($taskFile.LastWriteTimeUtc.Ticks -ne $taskTicks) { throw 'File modification time changed' }
 $taskWalk=$taskFile
 while ($null -ne $taskWalk -and $taskWalk.FullName.StartsWith($taskRoot,[StringComparison]::OrdinalIgnoreCase)) {
  if ($taskWalk.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Reparse point in output path' }
  $taskWalk=if($taskWalk.PSIsContainer){$taskWalk.Parent}else{$taskWalk.Directory}
 }
}
Confirm-TaskFile $taskTarget $taskRecord.removed_output $taskRecord.removed_output.stat_before
Confirm-TaskFile $taskKeep $taskRecord.canonical_output $taskRecord.canonical_output.stat
foreach($taskMeta in @($taskRecord.candidate_summary,$taskRecord.baseline_summary)) {
 $taskHash=(Get-FileHash -LiteralPath (Task-Path $taskMeta.path) -Algorithm SHA256).Hash.ToLowerInvariant()
 if($taskHash -ne $taskMeta.sha256){throw 'Accepted summary changed'}
}
if(-not $Execute){[pscustomobject]@{status='preflight_passed';target=$taskTarget;canonical=$taskKeep;bytes=$taskRecord.removed_output.bytes;deleted=$false}|ConvertTo-Json;exit 0}
$taskFree=(Get-PSDrive -Name D).Free
Remove-Item -LiteralPath $taskTarget
if(Test-Path -LiteralPath $taskTarget){throw 'Target still present'}
Confirm-TaskFile $taskKeep $taskRecord.canonical_output $taskRecord.canonical_output.stat
$taskRecord.status='completed';$taskRecord.deletion_executed=$true;$taskRecord.new_output_retained=$false
$taskRecord.canonical_raw_retained=$true;$taskRecord.completed_utc=[DateTime]::UtcNow.ToString('o')
$taskRecord.preflight=@{path=$taskPreflight;sha256=(Get-FileHash -LiteralPath $taskPreflight -Algorithm SHA256).Hash.ToLowerInvariant()}
$taskRecord.executor_tool_sha256=(Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash.ToLowerInvariant()
$taskRecord.free_bytes_before=$taskFree;$taskRecord.free_bytes_after=(Get-PSDrive -Name D).Free
$taskRecord|ConvertTo-Json -Depth 20|Set-Content -LiteralPath $taskReceipt -Encoding utf8
[pscustomobject]@{status='completed';removed_bytes=$taskRecord.removed_output.bytes;canonical_retained=$true;receipt=$taskReceipt}|ConvertTo-Json
