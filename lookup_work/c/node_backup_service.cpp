#define NOMINMAX
#include "node_backup_service.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <chrono>
#include <fstream>
#include <sstream>
#include <vector>

namespace {
#ifdef _WIN32
    const char backup_script[] = R"PS(
param([string]$Mode,[string]$Archive,[string]$Root,[string]$Result)
$ErrorActionPreference='Stop'
function Safe-Relative([string]$value) {
  $value=$value.Replace('\','/').TrimStart('/')
  if(!$value -or ($value.Split('/') | Where-Object { $_ -in @('','.','..') })) { throw 'Unsafe backup path' }
  return $value
}
try {
  $stage=Join-Path $env:TEMP ('2p2-backup-'+[guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Path $stage | Out-Null
  if($Mode -eq 'create') {
    $data=Join-Path $stage 'data'; New-Item -ItemType Directory -Path $data | Out-Null
    $identity=Join-Path $Root 'identity.dat'; $credential=Join-Path $Root 'local_credential.json'
    if(!(Test-Path -LiteralPath $identity) -or !(Test-Path -LiteralPath $credential)) { throw 'Identity or local credential is missing' }
    $node=((Get-Content -LiteralPath $identity -TotalCount 1) -as [string]).Trim()
    $cred=Get-Content -LiteralPath $credential -Raw | ConvertFrom-Json
    if($node.Length -ne 32 -or $cred.version -ne 2 -or $cred.algorithm -ne 'PBKDF2-SHA256' -or
       $cred.node_id -ne $node -or !$cred.salt -or !$cred.verifier) { throw 'Local credential does not match identity' }
    $sources=New-Object System.Collections.Generic.List[string]
    foreach($name in @('identity.dat','local_credential.json','bootstrap.dat','peers.dat','softpeers.dat','network_rules.dat','relay_permissions.dat')) {
      $path=Join-Path $Root $name; if(Test-Path -LiteralPath $path){$sources.Add($path)}
    }
    Get-ChildItem -LiteralPath $Root -Filter '*.log' -File | ForEach-Object {$sources.Add($_.FullName)}
    $mail=Join-Path $Root 'mail'; if(Test-Path -LiteralPath $mail){Get-ChildItem -LiteralPath $mail -File -Recurse | ForEach-Object {$sources.Add($_.FullName)}}
    $items=@()
    $rootFull=[IO.Path]::GetFullPath($Root).TrimEnd('\')
    foreach($source in $sources) {
      $sourceFull=[IO.Path]::GetFullPath($source)
      if(!$sourceFull.StartsWith($rootFull+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Backup source is outside node root'}
      $relative=$sourceFull.Substring($rootFull.Length+1).Replace('\','/')
      $target=Join-Path $data $relative; New-Item -ItemType Directory -Path ([IO.Path]::GetDirectoryName($target)) -Force | Out-Null
      if($relative -eq 'identity.dat'){Set-Content -LiteralPath $target -Value $node -NoNewline -Encoding UTF8}
      else{Copy-Item -LiteralPath $source -Destination $target -Force}
      $file=Get-Item -LiteralPath $target
      $items += [ordered]@{path=$relative;size=$file.Length;sha256=(Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()}
    }
    [ordered]@{format='2p2-node-backup';version=1;node_id=$node;created=[DateTimeOffset]::UtcNow.ToUnixTimeSeconds();files=$items} |
      ConvertTo-Json -Depth 5 -Compress | Set-Content -LiteralPath (Join-Path $stage 'backup.manifest.json') -NoNewline -Encoding UTF8
    $zip=$Archive+'.creating.zip'; if(Test-Path -LiteralPath $zip){Remove-Item -LiteralPath $zip -Force}
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal
    Move-Item -LiteralPath $zip -Destination $Archive -Force
    @{success=$true;message=$Archive;node_id=$node}|ConvertTo-Json -Compress|Set-Content -LiteralPath $Result -NoNewline
  } elseif($Mode -eq 'restore') {
    $zip=Join-Path $stage 'input.zip'; Copy-Item -LiteralPath $Archive -Destination $zip
    $extract=Join-Path $stage 'extract'; Expand-Archive -LiteralPath $zip -DestinationPath $extract
    $manifest=Get-Content -LiteralPath (Join-Path $extract 'backup.manifest.json') -Raw|ConvertFrom-Json
    if($manifest.format -ne '2p2-node-backup' -or $manifest.version -ne 1 -or $manifest.node_id.Length -ne 32){throw 'Unsupported backup'}
    $data=[IO.Path]::GetFullPath((Join-Path $extract 'data'))
    foreach($item in $manifest.files){
      $relative=Safe-Relative $item.path; $source=[IO.Path]::GetFullPath((Join-Path $data $relative))
      if(!$source.StartsWith($data,[StringComparison]::OrdinalIgnoreCase) -or !(Test-Path -LiteralPath $source)){throw 'Unsafe or missing backup entry'}
      $file=Get-Item -LiteralPath $source
      if($file.Length -ne $item.size -or (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash.ToLowerInvariant() -ne $item.sha256){throw 'Backup checksum failed'}
    }
    $identity=Join-Path $data 'identity.dat'; $credential=Join-Path $data 'local_credential.json'
    if(!(Test-Path -LiteralPath $identity) -or !(Test-Path -LiteralPath $credential)){throw 'Backup identity is incomplete'}
    $node=((Get-Content -LiteralPath $identity -TotalCount 1) -as [string]).Trim(); $cred=Get-Content -LiteralPath $credential -Raw|ConvertFrom-Json
    if($node -ne $manifest.node_id -or $cred.version -ne 2 -or $cred.algorithm -ne 'PBKDF2-SHA256' -or
       $cred.node_id -ne $node -or !$cred.salt -or !$cred.verifier){throw 'Local credential does not match backup identity'}
    foreach($item in $manifest.files){$relative=Safe-Relative $item.path;$source=Join-Path $data $relative;$target=Join-Path $Root $relative;New-Item -ItemType Directory -Path ([IO.Path]::GetDirectoryName($target)) -Force|Out-Null;Copy-Item -LiteralPath $source -Destination $target -Force}
    @{success=$true;message='Node data restored';node_id=$node}|ConvertTo-Json -Compress|Set-Content -LiteralPath $Result -NoNewline
  } else { throw 'Unknown backup mode' }
} catch {
  @{success=$false;message=$_.Exception.Message;node_id=''}|ConvertTo-Json -Compress|Set-Content -LiteralPath $Result -NoNewline
} finally { if($stage -and (Test-Path -LiteralPath $stage)){Remove-Item -LiteralPath $stage -Recurse -Force} }
)PS";

    std::wstring quote(const std::filesystem::path& value) { return L"\"" + value.wstring() + L"\""; }

    std::string json_value(const std::string& json, const std::string& key) {
        const auto marker = "\"" + key + "\":";
        auto pos = json.find(marker); if (pos == std::string::npos) return {};
        pos += marker.size();
        if (pos < json.size() && json[pos] == '"') { ++pos; auto end = json.find('"', pos); return end == std::string::npos ? "" : json.substr(pos, end - pos); }
        auto end = json.find_first_of(",}", pos); return json.substr(pos, end - pos);
    }

    NodeBackupOperationResult run(const wchar_t* mode, const std::filesystem::path& archive) {
        auto temp = std::filesystem::temp_directory_path() / (L"2p2-backup-run-" + std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(temp);
        auto script = temp / L"backup.ps1"; auto result = temp / L"result.json";
        { std::ofstream out(script, std::ios::binary); out << backup_script; }
        auto root = std::filesystem::current_path();
        std::wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + quote(script) +
            L" -Mode " + mode + L" -Archive " + quote(archive) + L" -Root " + quote(root) + L" -Result " + quote(result);
        STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        std::vector<wchar_t> mutable_command(command.begin(), command.end()); mutable_command.push_back(L'\0');
        if (!CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
            return { false, "Cannot start Windows backup service" };
        WaitForSingleObject(process.hProcess, INFINITE); CloseHandle(process.hThread); CloseHandle(process.hProcess);
        std::ifstream input(result, std::ios::binary);
        std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        std::error_code ec; std::filesystem::remove_all(temp, ec);
        return { json_value(json, "success") == "true", json_value(json, "message"), json_value(json, "node_id") };
    }
#endif
}

#ifdef _WIN32
NodeBackupOperationResult NodeBackupService::create(const std::filesystem::path& archive) { return run(L"create", archive); }
NodeBackupOperationResult NodeBackupService::restore(const std::filesystem::path& archive) { return run(L"restore", archive); }
#else
NodeBackupOperationResult NodeBackupService::create(const std::filesystem::path&)
{
    return { false, "Backup service is only implemented on Windows in this build" };
}

NodeBackupOperationResult NodeBackupService::restore(const std::filesystem::path&)
{
    return { false, "Backup restore is only implemented on Windows in this build" };
}
#endif
