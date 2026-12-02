<#
Installs brace on Windows. It downloads the release zip, checks it against the
release's SHA256SUMS, installs brace.exe to %LOCALAPPDATA%\Programs\brace\bin
and adds that folder to your user PATH. It needs no admin rights.

Usage, in Windows PowerShell 5.1 or PowerShell 7. Set any of the variables below
in the same session first:
    $env:BRACE_VERSION = '0.1.2'
    irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 | iex

Environment variables:
    BRACE_VERSION         version to install, X.Y.Z or vX.Y.Z (default: the latest release)
    BRACE_INSTALL_DIR     folder for brace.exe (default: %LOCALAPPDATA%\Programs\brace\bin)
    BRACE_NO_MODIFY_PATH  set to 1 to leave PATH alone
    BRACE_DOWNLOAD_BASE   replaces https://github.com/KrzysztofDomanski/brace/releases,
                          for mirrors and tests

For the installer tests only; do not set them:
    BRACE_TEST_PLATFORM         replaces platform detection, for example Windows-ARM64
    BRACE_TEST_ENVIRONMENT_KEY  key under HKCU\Software\brace-installer-tests whose Path
                                is changed instead of Environment
#>

function Install-Brace {
    Set-StrictMode -Version 3.0
    $ErrorActionPreference = 'Stop'
    # Windows PowerShell redraws its progress bar for every downloaded block, which slows downloads a lot.
    $ProgressPreference = 'SilentlyContinue'

    # The helpers are defined inside this function so that an iex run drops them when it returns
    # instead of leaving them in the caller's session. The install itself runs at the end.
    function Invoke-BraceInstall {
        [CmdletBinding()]
        param([string]$TempDirectory)
        $target = Get-BraceTarget
        $base = Get-DownloadBase
        $installDirectory = Get-InstallDirectory
        $environmentKey = Get-EnvironmentKey
        try { New-Item -ItemType Directory -Path $TempDirectory | Out-Null }
        catch {
            throw ("could not create the temporary folder ${TempDirectory}: $((Get-ErrorText -ErrorRecord $_).TrimEnd('.')); " +
                'set TMP to a writable folder')
        }
        $version = Resolve-BraceVersion -Base $base

        $topFolder = "brace-$version-$target"
        $asset = "$topFolder.zip"
        $sumsPath = Join-Path -Path $TempDirectory -ChildPath 'SHA256SUMS'
        $archivePath = Join-Path -Path $TempDirectory -ChildPath $asset
        $sumsUrl = "$base/download/v$version/SHA256SUMS"
        $archiveUrl = "$base/download/v$version/$asset"
        # A 404 means the version does not exist only when the user named it. For the latest
        # release, and for the archive once SHA256SUMS has arrived, it is a server problem.
        $sumsNotFound = Get-HttpErrorMessage -Url $sumsUrl
        if ($env:BRACE_VERSION) { $sumsNotFound = "brace $version not found; see $base for the released versions" }
        Get-ReleaseFile -Url $sumsUrl -Path $sumsPath -NotFoundMessage $sumsNotFound
        Get-ReleaseFile -Url $archiveUrl -Path $archivePath -NotFoundMessage (Get-HttpErrorMessage -Url $archiveUrl)
        $expectedHash = Get-ExpectedHash -SumsPath $sumsPath -Asset $asset
        Confirm-ArchiveHash -Path $archivePath -Asset $asset -ExpectedHash $expectedHash

        $extractDirectory = Join-Path -Path $TempDirectory -ChildPath 'extract'
        $extracted = Expand-BraceArchive -Archive $archivePath -Destination $extractDirectory -TopFolder $topFolder
        # Run the extracted binary before replacing anything, so a build that cannot run
        # on this machine leaves the old install in place.
        Confirm-BraceVersion -Executable $extracted -Version $version
        $installed = Install-BraceBinary -Source $extracted -Directory $installDirectory
        Confirm-BraceVersion -Executable $installed -Version $version
        Write-Host "Installed brace $version to $installed"
        Add-BracePath -Directory $installDirectory -KeyPath $environmentKey
    }

    function Get-TempDirectoryPath {
        # Windows PowerShell's GetTempPath throws when TMP holds a character such as | or <.
        # Combine does not check that the drive exists, so a TMP on a missing drive fails at
        # New-Item, which names TMP as the thing to fix.
        try { return [IO.Path]::Combine([IO.Path]::GetTempPath(), 'brace-install-' + [guid]::NewGuid()) }
        catch {
            throw ("could not create the temporary folder: $((Get-ErrorText -ErrorRecord $_).TrimEnd('.')); " +
                'set TMP to a writable folder')
        }
    }

    function Get-BraceTarget {
        $platform = $env:BRACE_TEST_PLATFORM
        if (-not $platform) { $platform = Get-HostPlatform }
        switch ($platform) {
            'Windows-AMD64' { return 'Windows-AMD64' }
            'Windows-ARM64' {
                Write-Host 'brace has no Windows ARM64 build; installing the x64 build, which runs under emulation'
                return 'Windows-AMD64'
            }
            'Windows-x86' { throw 'brace needs 64-bit Windows; there is no 32-bit build' }
        }
        if (-not $platform.StartsWith('Windows-')) {
            $installSh = 'https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh'
            throw "install.ps1 is for Windows; on Linux and macOS use install.sh: curl -fsSL $installSh | sh"
        }
        throw ("no brace build for $($platform -replace '-', ' '). Builds exist for Windows x64, which also runs on ARM64; " +
            'see https://github.com/KrzysztofDomanski/brace#from-source to build from source')
    }

    function Get-HostPlatform {
        $os = [Environment]::OSVersion.Platform
        if ($os -ne [PlatformID]::Win32NT) { return "$os" }
        # The machine-wide value names the real CPU even inside an emulated or 32-bit PowerShell.
        $key = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
        $architecture = (Get-ItemProperty -LiteralPath $key -Name 'PROCESSOR_ARCHITECTURE').PROCESSOR_ARCHITECTURE
        return "Windows-$architecture"
    }

    function Get-DownloadBase {
        if (-not $env:BRACE_DOWNLOAD_BASE) { return 'https://github.com/KrzysztofDomanski/brace/releases' }
        $base = $env:BRACE_DOWNLOAD_BASE.TrimEnd('/')
        # Case-sensitive, as in install.sh, because the https checks below compare the scheme exactly.
        if ($base -cnotmatch '^https?://') { throw "BRACE_DOWNLOAD_BASE must start with https:// or http://, not '$base'" }
        if ($base -cmatch '^http://') {
            [Console]::Error.WriteLine("warning: $base is plain http; use it only for tests")
        }
        Write-Host "using downloads from $base"
        return $base
    }

    function Get-InstallDirectory {
        $directory = $env:BRACE_INSTALL_DIR
        if (-not $directory) {
            if (-not $env:LOCALAPPDATA) {
                throw 'LOCALAPPDATA is not set; set BRACE_INSTALL_DIR to the folder for brace.exe'
            }
            $directory = Join-Path -Path $env:LOCALAPPDATA -ChildPath 'Programs\brace\bin'
        }
        # A relative folder means nothing on PATH, so it is resolved against the current location.
        $directory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($directory)
        # PATH splits entries at ';', and the registry value expands %NAME% at logon, which would
        # point PATH at a folder other than the one brace.exe went to.
        if ($directory -match '[;%]') {
            throw ("the install folder '$directory' contains ';' or '%', which PATH cannot hold; " +
                'pick another BRACE_INSTALL_DIR')
        }
        return $directory
    }

    function Get-EnvironmentKey {
        $keyPath = $env:BRACE_TEST_ENVIRONMENT_KEY
        if (-not $keyPath) { return 'Environment' }
        if ($keyPath -notmatch '^Software\\brace-installer-tests\\[0-9A-Za-z-]+\z') {
            throw "BRACE_TEST_ENVIRONMENT_KEY must be a key under Software\brace-installer-tests, not '$keyPath'"
        }
        return $keyPath
    }

    function Resolve-BraceVersion {
        [CmdletBinding()]
        param([string]$Base)
        $requested = $env:BRACE_VERSION
        if (-not $requested) { return Get-LatestVersion -Base $Base }
        $version = $requested -replace '^v', ''
        if ($version -cnotmatch '^[0-9]+\.[0-9]+\.[0-9]+\z') {
            throw "BRACE_VERSION must look like 1.2.3 or v1.2.3, not '$requested'"
        }
        return $version
    }

    function Get-LatestVersion {
        [CmdletBinding()]
        param([string]$Base)
        # GitHub redirects releases/latest to releases/tag/v<version>. Reading the redirect
        # instead of calling the API avoids its rate limit.
        $url = "$Base/latest"
        $failure = "could not find the latest brace release at $url; set BRACE_VERSION to pick one"
        $request = [Net.HttpWebRequest]::Create($url)
        $request.Method = 'HEAD'
        $request.AllowAutoRedirect = $false
        $request.Timeout = 30000
        try { $response = $request.GetResponse() }
        catch { throw "$failure ($(Get-ErrorText -ErrorRecord $_))" }
        try { $location = $response.Headers['Location'] }
        finally { $response.Dispose() }
        if (-not $location) { throw $failure }
        $target = $null
        if (-not [Uri]::TryCreate([Uri]$url, [string]$location, [ref]$target)) { throw $failure }
        Assert-HttpsKept -Url $url -Target $target
        if ($location -cmatch '/tag/v?([0-9]+\.[0-9]+\.[0-9]+)\z') { return $Matches[1] }
        throw $failure
    }

    function Assert-HttpsKept {
        [CmdletBinding()]
        param([string]$Url, [Uri]$Target)
        # SHA256SUMS fetched over plain http would vouch for any archive. Only an http base,
        # which is a test setup, may be sent to http, and no base to any other scheme.
        $allowedSchemes = @('https')
        if ($Url -cmatch '^http://') { $allowedSchemes = @('http', 'https') }
        if ($allowedSchemes -cnotcontains $Target.Scheme) { throw (Get-RedirectRefusal -Url $Url) }
    }

    function Get-RedirectRefusal {
        [CmdletBinding()]
        param([string]$Url)
        return "$Url redirected to an address that is not https, so the download was refused"
    }

    function Get-HttpErrorMessage {
        [CmdletBinding()]
        param([string]$Url)
        return ("could not download ${Url}: the server answered with an HTTP error; " +
            'check the network connection and run the installer again')
    }

    function Get-ReleaseFile {
        [CmdletBinding()]
        param([string]$Url, [string]$Path, [string]$NotFoundMessage)
        # Windows PowerShell follows a redirect from https to plain http and back without a word,
        # so redirects are followed here one at a time, and each target is checked before it is
        # requested.
        $maxRedirects = 10
        $redirects = 0
        $address = [Uri]$Url
        $answer = Invoke-ReleaseRequest -Url $Url -Address $address -NotFoundMessage $NotFoundMessage
        while (Test-Redirect -Answer $answer) {
            if (++$redirects -gt $maxRedirects) {
                throw ("could not download ${Url}: it redirected more than $maxRedirects times; " +
                    'check the network connection and run the installer again')
            }
            $address = Get-RedirectTarget -Url $Url -From $address -Answer $answer
            $answer = Invoke-ReleaseRequest -Url $Url -Address $address -NotFoundMessage $NotFoundMessage
        }
        # Windows PowerShell reads -OutFile as a wildcard, so a TMP holding [ or ] fails there.
        # The response is buffered instead; RawContentStream is a MemoryStream of the raw bytes
        # in both 5.1 and 7, and WriteAllBytes takes the path literally.
        try { [IO.File]::WriteAllBytes($Path, $answer.RawContentStream.ToArray()) }
        catch { throw "could not save ${Path}: $((Get-ErrorText -ErrorRecord $_).TrimEnd('.'))" }
    }

    function Invoke-ReleaseRequest {
        # Returns the answer to one request for $Address, a file or a redirect. Errors name $Url,
        # the address the download started from.
        [CmdletBinding()]
        param([string]$Url, [Uri]$Address, [string]$NotFoundMessage)
        # With redirects off, both shells report a redirect as an error but still return it, so
        # that error is ignored. PowerShell 7 also needs SkipHttpErrorCheck to return it, and then
        # returns HTTP errors too, where Windows PowerShell throws them.
        try {
            if ($PSVersionTable.PSVersion.Major -ge 7) {
                $answer = Invoke-WebRequest -UseBasicParsing -Uri $Address -MaximumRedirection 0 -ErrorAction Ignore -SkipHttpErrorCheck
            }
            else { $answer = Invoke-WebRequest -UseBasicParsing -Uri $Address -MaximumRedirection 0 -ErrorAction Ignore }
        }
        catch {
            # PowerShell 7.4 and later refuse a redirect from https to http even when not following it.
            if ($_.FullyQualifiedErrorId -like 'InsecureRedirection,*') { throw (Get-RedirectRefusal -Url $Url) }
            # Windows PowerShell's WebException holds the response, when one arrived.
            $response = $_.Exception.PSObject.Properties['Response']
            if ($null -ne $response -and $null -ne $response.Value -and [int]$response.Value.StatusCode -eq 404) {
                throw $NotFoundMessage
            }
            throw ("could not download ${Url}: $((Get-ErrorText -ErrorRecord $_).TrimEnd('.')); " +
                'check the network connection and run the installer again')
        }
        $status = [int]$answer.StatusCode
        if ($status -eq 404) { throw $NotFoundMessage }
        if (($status -lt 200 -or $status -ge 300) -and -not (Test-Redirect -Answer $answer)) {
            throw ("could not download ${Url}: the server answered with HTTP status $status " +
                "($($answer.StatusDescription)); check the network connection and run the installer again")
        }
        return $answer
    }

    function Test-Redirect {
        [CmdletBinding()]
        param([Microsoft.PowerShell.Commands.WebResponseObject]$Answer)
        return [int]$Answer.StatusCode -in 301, 302, 303, 307, 308
    }

    function Get-RedirectTarget {
        [CmdletBinding()]
        param([string]$Url, [Uri]$From, [Microsoft.PowerShell.Commands.WebResponseObject]$Answer)
        # Windows PowerShell gives the header as a string, PowerShell 7 as an array of strings.
        $location = @($Answer.Headers['Location'])[0]
        $target = $null
        if (-not $location -or -not [Uri]::TryCreate($From, [string]$location, [ref]$target)) {
            throw ("could not download ${Url}: $From redirected without a valid Location; " +
                'check the network connection and run the installer again')
        }
        Assert-HttpsKept -Url $Url -Target $target
        return $target
    }

    function Get-ErrorText {
        [CmdletBinding()]
        param([Management.Automation.ErrorRecord]$ErrorRecord)
        # The innermost message names the cause ("connection refused") without .NET's wrapping text.
        $exception = $ErrorRecord.Exception
        while ($null -ne $exception.InnerException) { $exception = $exception.InnerException }
        return $exception.Message
    }

    function Get-ExpectedHash {
        [CmdletBinding()]
        param([string]$SumsPath, [string]$Asset)
        $digests = @(Get-Content -LiteralPath $SumsPath | ForEach-Object {
                $fields = $_ -split '  ', 2
                if ($fields.Count -eq 2 -and $fields[1] -ceq $Asset) { $fields[0] }
            })
        if ($digests.Count -gt 1) { throw "SHA256SUMS has more than one line for $Asset" }
        if ($digests.Count -eq 0 -or $digests[0] -cnotmatch '^[0-9a-f]{64}\z') {
            throw "SHA256SUMS has no valid SHA-256 digest for $Asset"
        }
        return $digests[0]
    }

    function Confirm-ArchiveHash {
        [CmdletBinding()]
        param([string]$Path, [string]$Asset, [string]$ExpectedHash)
        $actualHash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actualHash -cne $ExpectedHash) {
            throw ("checksum mismatch for ${Asset}: expected $ExpectedHash, got $actualHash; nothing was installed. " +
                'Run the installer again, and report it at https://github.com/KrzysztofDomanski/brace/issues ' +
                'if it fails the same way')
        }
    }

    function Expand-BraceArchive {
        [CmdletBinding()]
        param([string]$Archive, [string]$Destination, [string]$TopFolder)
        $assetName = Split-Path -Path $Archive -Leaf
        # Windows PowerShell may still show a short progress bar here: Expand-Archive lives in a
        # module and reads the global $ProgressPreference, not this function's.
        try { Expand-Archive -LiteralPath $Archive -DestinationPath $Destination }
        catch { throw "could not extract ${assetName}: $(Get-ErrorText -ErrorRecord $_)" }
        $executable = Join-Path -Path $Destination -ChildPath "$TopFolder\bin\brace.exe"
        # Only a plain file may leave the extract folder, never a link to somewhere else.
        $isFile = Test-Path -LiteralPath $executable -PathType Leaf
        if (-not $isFile -or (Get-Item -LiteralPath $executable).Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "$assetName does not contain $TopFolder/bin/brace.exe"
        }
        return $executable
    }

    function Confirm-BraceVersion {
        [CmdletBinding()]
        param([string]$Executable, [string]$Version)
        try { $printed = (& $Executable --version | Out-String).Trim() }
        catch { throw "could not run ${Executable}: $(Get-ErrorText -ErrorRecord $_)" }
        if ($LASTEXITCODE -ne 0 -or $printed -cne "brace $Version") {
            throw ("brace --version from $Executable printed '$printed' and exited with $LASTEXITCODE; " +
                "expected 'brace $Version'")
        }
    }

    function Install-BraceBinary {
        [CmdletBinding()]
        param([string]$Source, [string]$Directory)
        $target = Join-Path -Path $Directory -ChildPath 'brace.exe'
        $staged = Join-Path -Path $Directory -ChildPath 'brace.exe.new'
        try {
            New-Item -ItemType Directory -Path $Directory -Force | Out-Null
            Copy-Item -LiteralPath $Source -Destination $staged -Force
        }
        catch { throw "could not copy brace.exe to ${Directory}: $(Get-ErrorText -ErrorRecord $_)" }
        # Both files sit in one folder, so the move is a rename and never leaves a half-written brace.exe.
        try {
            Move-Item -LiteralPath $staged -Destination $target -Force
        }
        catch [IO.IOException], [UnauthorizedAccessException] {
            throw "brace.exe in $Directory is in use; close running brace processes and run the installer again"
        }
        finally {
            if (Test-Path -LiteralPath $staged) { Remove-Item -LiteralPath $staged -Force }
        }
        return $target
    }

    function Add-BracePath {
        [CmdletBinding()]
        param([string]$Directory, [string]$KeyPath)
        if ($env:BRACE_NO_MODIFY_PATH -eq '1') {
            Write-Host ('BRACE_NO_MODIFY_PATH is set, so PATH was not changed. ' +
                "To use brace, add $Directory to your user PATH.")
            return
        }
        if (Add-UserPath -Directory $Directory -KeyPath $KeyPath) {
            Send-EnvironmentChange
            Write-Host "Added $Directory to the user PATH"
            # Under iex the session PATH below makes brace usable now; a file run may be a child
            # process whose PATH dies with it.
            if ($PSCommandPath) { Write-Host 'Open a new terminal to use brace.' }
            else { Write-Host 'brace works in this window now; reopen any other terminals to use it there.' }
        }
        else {
            Write-Host "$Directory is already on the user PATH"
        }
        if (-not (Test-PathEntry -PathList "$env:Path" -Directory $Directory)) {
            $env:Path = Join-PathList -PathList "$env:Path" -Directory $Directory
        }
    }

    function Add-UserPath {
        # Returns $true when it wrote the folder, $false when PATH already had it.
        [CmdletBinding()]
        param([string]$Directory, [string]$KeyPath)
        # The registry is used instead of [Environment]::SetEnvironmentVariable, which would
        # turn REG_EXPAND_SZ into REG_SZ and expand every %VAR% entry.
        $failure = "could not change the user PATH in HKCU\$KeyPath"
        try { $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey($KeyPath) }
        catch { throw "${failure}: $(Get-ErrorText -ErrorRecord $_)" }
        try {
            $kind = [Microsoft.Win32.RegistryValueKind]::ExpandString
            if ($key.GetValueNames() -contains 'Path') { $kind = $key.GetValueKind('Path') }
            if ($kind -ne 'String' -and $kind -ne 'ExpandString') {
                throw "the user PATH has registry type $kind; add $Directory to it by hand"
            }
            $raw = $key.GetValue('Path', '', [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            if (Test-PathEntry -PathList $raw -Directory $Directory) { return $false }
            try { $key.SetValue('Path', (Join-PathList -PathList $raw -Directory $Directory), $kind) }
            catch { throw "${failure}: $(Get-ErrorText -ErrorRecord $_)" }
            return $true
        }
        finally {
            $key.Dispose()
        }
    }

    function Test-PathEntry {
        [CmdletBinding()]
        param([string]$PathList, [string]$Directory)
        $wanted = $Directory.Trim().TrimEnd('\')
        foreach ($entry in $PathList.Split(';')) {
            $written = $entry.Trim().TrimEnd('\')
            $expanded = [Environment]::ExpandEnvironmentVariables($entry).Trim().TrimEnd('\')
            if ($written -ieq $wanted -or $expanded -ieq $wanted) { return $true }
        }
        return $false
    }

    function Join-PathList {
        [CmdletBinding()]
        param([string]$PathList, [string]$Directory)
        $kept = $PathList.TrimEnd(';')
        if (-not $kept) { return $Directory }
        return "$kept;$Directory"
    }

    function Send-EnvironmentChange {
        # Explorer, and the terminals it starts, re-read the user environment only after this broadcast.
        if (-not ('BraceInstaller.NativeMethods' -as [type])) {
            Add-Type -Namespace BraceInstaller -Name NativeMethods -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)]
public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint msg, UIntPtr wParam, string lParam,
    uint flags, uint timeout, out UIntPtr result);
'@
        }
        $broadcast = [IntPtr]0xffff
        $settingChange = 0x1a
        $abortIfHung = 0x2
        $result = [UIntPtr]::Zero
        $timeoutMs = 5000
        $null = [BraceInstaller.NativeMethods]::SendMessageTimeout(
            $broadcast, $settingChange, [UIntPtr]::Zero, 'Environment', $abortIfHung, $timeoutMs, [ref]$result)
    }

    # The protocol list is process-wide, so the caller's value is put back when the install ends.
    $callerProtocols = [Net.ServicePointManager]::SecurityProtocol
    # Set before the try, so that the finally can tell whether a temporary folder was ever named.
    $tempDirectory = $null
    try {
        [Net.ServicePointManager]::SecurityProtocol = $callerProtocols -bor [Net.SecurityProtocolType]::Tls12
        $tempDirectory = Get-TempDirectoryPath
        Invoke-BraceInstall -TempDirectory $tempDirectory
    }
    catch {
        $message = "error: $($_.Exception.Message)"
        # $PSCommandPath is set only when this text runs from a file; under iex it is empty.
        # There exit would close the user's shell, or end the script that called iex before
        # it can catch the error, so the error is thrown instead.
        if ($PSCommandPath) {
            [Console]::Error.WriteLine($message)
            exit 1
        }
        throw $message
    }
    finally {
        [Net.ServicePointManager]::SecurityProtocol = $callerProtocols
        # Defender can hold the just-run brace.exe open for a moment; a leftover folder in TEMP
        # must not turn a finished install into an error.
        if ($null -ne $tempDirectory -and (Test-Path -LiteralPath $tempDirectory)) {
            try { Remove-Item -LiteralPath $tempDirectory -Recurse -Force }
            catch { [Console]::Error.WriteLine("warning: could not remove $tempDirectory; delete it by hand") }
        }
    }
}

Install-Brace
