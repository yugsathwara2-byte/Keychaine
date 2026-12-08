@echo off
cd /d "%~dp0"

echo ============================================
echo   Smart Keychain - Push to GitHub Helper
echo ============================================
echo.
echo 1. Go to https://github.com/new and create an EMPTY repository
echo    (do NOT check "Add a README" or ".gitignore").
echo 2. Copy the repository HTTPS URL, e.g.:
echo    https://github.com/yourname/smart-keychain.git
echo.

set /p REPO_URL="Paste your GitHub Repo HTTPS URL here: "
if "%REPO_URL%"=="" (
    echo No URL entered. Exiting.
    pause
    exit /b 1
)

git add .
git commit -m "Update Smart Keychain project" 2>nul

git remote remove origin 2>nul
git remote add origin "%REPO_URL%"
git branch -M main
git push -u origin main

echo.
if %ERRORLEVEL% EQU 0 (
    echo SUCCESS! Open your GitHub repo -> "Actions" tab to download your APK!
) else (
    echo Push failed. Check your GitHub URL or sign in when prompted.
)
pause
