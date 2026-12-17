@echo off
setlocal enabledelayedexpansion

REM ============================================
REM Sign Windows MSI Release Artifacts
REM ============================================
REM Usage: sign_release.cmd <version> [--binaries]
REM Example: sign_release.cmd 2026.2.0
REM
REM Signs the first-party executables inside the portable zips (rebuilding the zips and MSIs from the signed
REM tree, tools\cicd\repack_signed.ps1), then the MSIs, then uploads both. That is opt-in (--binaries) until one
REM rehearsal with the real token has passed; without it only the installer containers are signed, as before.
REM See docs/design/SIGN_WINDOWS_BINARIES.md.
REM
REM Only the two installers objeck-windows-{x64,arm64}_<version>.msi are signed and uploaded; the release must
REM have both.
REM
REM A run that stops after the files are signed and verified (an upload, the SHA256SUMS step) keeps them in
REM %USERPROFILE%\.objeck\staging\<version>, and running the same command again publishes those files instead
REM of starting over: a release with some assets already replaced cannot be rebuilt from what it serves.
REM
REM Prerequisites:
REM   - SafeNet eToken USB plugged in
REM   - GitHub CLI (gh) authenticated
REM   - Windows SDK signtool in PATH
REM ============================================

if [%1]==[] (
    echo Usage: sign_release.cmd ^<version^>
    echo Example: sign_release.cmd 2026.2.0
    exit /b 1
)

set VERSION=%1
set MSI_ONLY=1
if /i "%~2"=="--binaries" set MSI_ONLY=0
REM one folder per version, outside any checkout, so a rerun finds it from whatever directory it starts in
set STAGING=%USERPROFILE%\.objeck\staging\%VERSION%
set X64_MSI=%STAGING%\objeck-windows-x64_%VERSION%.msi
set ARM_MSI=%STAGING%\objeck-windows-arm64_%VERSION%.msi
set READY=%STAGING%\ready_to_publish.txt
set SIGNTOOL="C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe"
set GH="C:\Program Files\GitHub CLI\gh.exe"
set TIMESTAMP=http://timestamp.sectigo.com

REM Select the certificate by thumbprint, NOT with /a.
REM
REM /a picks the "best" VALID certificate, and this machine's store holds three
REM valid code-signing certs with private keys -- CN=Randy Hollines (the Sectigo
REM token cert), plus self-signed CN=LVS Dev and CN=localhost. /a worked when the
REM token was the only candidate; now it could pick a self-signed cert and produce
REM installers that carry a signature yet fail every trust check, which is worse
REM than shipping them unsigned.
REM
REM CN=Randy Hollines, issued by Sectigo Public Code Signing CA R36, expires
REM 2028-05-25. On renewal, get the new value with the token plugged in:
REM   powershell -c "Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Format-List Subject,Thumbprint,NotAfter"
set THUMBPRINT=6DEAD3A9C58C82DD3CE979DBDFAF64CC964C0A46

echo.
echo ============================================
echo  Signing Release v%VERSION%
echo ============================================
echo.

REM An earlier run got as far as publishing: finish it with the same files, whatever the arguments say now.
if not exist "%READY%" goto fresh
set /p MSI_ONLY=<"%READY%"
echo Resuming: an earlier run signed and verified these files but did not finish publishing them.
echo   %STAGING%
echo To start again from the published assets instead, delete that folder.
echo.
goto verify_signatures

:fresh
if exist "%STAGING%" rmdir /s /q "%STAGING%"
mkdir "%STAGING%"
if "%MSI_ONLY%"=="0" goto repack

REM Download the two installers by name: anything else on the release is not ours to sign.
echo Downloading MSI from GitHub release v%VERSION%...
%GH% release download v%VERSION% --pattern "objeck-windows-x64_%VERSION%.msi" --pattern "objeck-windows-arm64_%VERSION%.msi" --dir "%STAGING%"
if errorlevel 1 (
    echo.
    echo ERROR: Failed to download MSI from release v%VERSION%
    echo Make sure the release exists and has MSI files.
    goto failed
)
goto have_msis

:repack
REM Rebuild both packages from a tree whose executables are signed. This runs BEFORE anything is uploaded, so
REM a failure here (token, WiX, a file-list mismatch) leaves the published release exactly as it was.
%GH% release download v%VERSION% --pattern SHA256SUMS --pattern "objeck-windows-*.zip" --dir "%STAGING%"
if errorlevel 1 (
    echo ERROR: could not download the zips and SHA256SUMS; nothing was signed or uploaded.
    goto failed
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0repack_signed.ps1" -Version %VERSION% -Staging "%STAGING%"
if errorlevel 1 (
    echo.
    echo ERROR: repacking with signed executables failed. The release was not touched. The message above says why;
    echo        fix it and rerun, or drop --binaries to sign just the installers.
    goto failed
)
for %%a in (x64 arm64) do (
    copy /y "%STAGING%\repack\%%a\out\objeck-windows-%%a_%VERSION%.msi" "%STAGING%\" >nul
    if errorlevel 1 ( echo ERROR: no repacked %%a MSI & goto failed )
)

:have_msis
if not exist "%X64_MSI%" (
    echo ERROR: no x64 installer in %STAGING%
    goto failed
)
if not exist "%ARM_MSI%" (
    echo ERROR: no arm64 installer in %STAGING%
    goto failed
)
echo.
echo Installers to sign:
dir /b "%STAGING%\*.msi"
echo.

REM How to sign. If tools\cicd\token_pin.ps1 -Set was run, the token password is read from its
REM DPAPI-protected file and signing needs no one at the keyboard (sign_with_saved_pin.ps1 also checks the
REM installers against the CI-built SHA256SUMS first). Otherwise fall back to the interactive prompt.
if exist "%USERPROFILE%\.objeck\token_pin.dpapi" goto sign_saved_pin

REM ---- interactive: ALL the MSIs in ONE signtool run, so the token asks for its password once per release.
REM The "Token Logon" prompt is a signtool window that can open behind everything; the helper raises it.
REM It never reads or types the password: you do that.
start "" /b powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0focus_token_logon.ps1"
echo Signing all installers in one run.
echo Enter your SafeNet token password in the "Token Logon" window (it is brought to the front).
echo.
%SIGNTOOL% sign /tr %TIMESTAMP% /td SHA256 /fd SHA256 /sha1 %THUMBPRINT% "%X64_MSI%" "%ARM_MSI%"
if errorlevel 1 (
    echo.
    echo ERROR: Failed to sign the installers
    echo Make sure your SafeNet eToken USB is plugged in and the password was accepted.
    goto failed
)
echo.
goto verify_signatures

:sign_saved_pin
echo Using the saved token password (tools\cicd\token_pin.ps1); no prompt.
REM A repacked MSI is not what CI built, so it cannot match SHA256SUMS; the zip it came from was checked
REM against it (and the manifest is already in staging then: gh refuses to download a file twice).
set MANIFEST_ARG=
if "%MSI_ONLY%"=="0" goto run_saved_pin
%GH% release download v%VERSION% --pattern SHA256SUMS --dir "%STAGING%"
if errorlevel 1 (
    echo ERROR: could not download SHA256SUMS to check the installers against; not signing unattended.
    goto failed
)
set MANIFEST_ARG=-ManifestFile "%STAGING%\SHA256SUMS"
:run_saved_pin
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0sign_with_saved_pin.ps1" -Dir "%STAGING%" %MANIFEST_ARG%
if errorlevel 1 (
    echo.
    echo ERROR: unattended signing did not complete. The message above says why.
    goto failed
)
echo.

:verify_signatures
REM Verify every signature
for %%f in ("%X64_MSI%" "%ARM_MSI%") do (
    echo Verifying signature on %%~nxf...
    %SIGNTOOL% verify /pa "%%~f"
    if errorlevel 1 (
        echo ERROR: Signature verification failed for %%~nxf
        goto failed
    )
    echo Verified: %%~nxf
    echo.
)

REM From here the release changes. Record that these files are the ones to publish; see the top of this file.
>"%READY%" echo %MSI_ONLY%

REM Upload signed MSI back to release
echo Uploading signed MSI files to release v%VERSION%...
if "%MSI_ONLY%"=="0" (
    for %%a in (x64 arm64) do (
        %GH% release upload v%VERSION% "%STAGING%\repack\%%a\out\objeck-windows-%%a_%VERSION%.zip" --clobber
        if errorlevel 1 (
            echo ERROR: Failed to upload the %%a zip. Run the same command again to finish publishing.
            goto failed
        )
        echo Uploaded: objeck-windows-%%a_%VERSION%.zip
    )
)
for %%f in ("%X64_MSI%" "%ARM_MSI%") do (
    %GH% release upload v%VERSION% "%%~f" --clobber
    if errorlevel 1 (
        echo ERROR: Failed to upload %%~nxf. Run the same command again to finish publishing.
        goto failed
    )
    echo Uploaded: %%~nxf
)

REM Regenerate SHA256SUMS -- signing REWROTE the MSIs, so the manifest published
REM alongside them now describes bytes that no longer exist. Without this, every
REM user running `sha256sum -c SHA256SUMS` sees both Windows installers FAIL --
REM which is what v2026.8.3 shipped, because this step lived only in a human's
REM memory and in post_release.sh's gate 4. Signing is not finished until the
REM manifest describes the signed bytes.
echo.
echo Regenerating SHA256SUMS for the signed installers and zips...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0update_sha256sums.ps1" %VERSION%
if errorlevel 1 (
    echo.
    echo ERROR: the post-signing manifest step FAILED. It does two things and
    echo        the output above says which one stopped:
    echo.
    echo          1. regenerate SHA256SUMS over the signed MSIs and upload it
    echo          2. re-sign it in CI, because the signature published with
    echo             the release describes the manifest as it was before 1
    echo.
    echo        Stopping at 1 leaves hashes that do not match the signed
    echo        installers. Stopping at 2 leaves correct hashes that obu
    echo        REFUSES, so "obu update" will not install this release at
    echo        all. Do not announce until one of these reports success:
    echo.
    echo          powershell -File tools\cicd\update_sha256sums.ps1 %VERSION%
    echo          gh workflow run resign-manifest.yml -f version=%VERSION%
    goto failed
)

REM Cleanup
rmdir /s /q "%STAGING%"

REM Tell tools\cicd\auto_sign.ps1 (the scheduled task) that this release is signed, so it does not sign it again.
if not exist "%USERPROFILE%\.objeck" mkdir "%USERPROFILE%\.objeck"
echo %DATE% %TIME% signed by sign_release.cmd> "%USERPROFILE%\.objeck\signed_%VERSION%.txt"

echo.
echo ============================================
echo  Signing complete for v%VERSION%
echo ============================================
echo.
echo Release: https://github.com/objeck/objeck-lang/releases/tag/v%VERSION%
echo.
exit /b 0

REM Every failure leaves through here. "exit /b 1" inside a FOR block reached the caller of "cmd /c" as 0,
REM so auto_sign.ps1 recorded a failed publish as a signed release.
:failed
exit /b 1
