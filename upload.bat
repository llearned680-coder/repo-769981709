@echo off
powershell -Command "$n='repo-'+(Get-Random); git init; git branch -M main; git add .; git commit -m 'upload'; gh repo create $n --public --source=. --push; $u=(gh repo view $n --json url -q .url); $u.Trim() | Set-Clipboard; Write-Host 'ГОТОВО! Ссылка в буфере:' $u -ForegroundColor Green"
pause
