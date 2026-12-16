@echo off
chcp 65001 >nul
powershell -NoProfile -Command ^
  "Remove-Item -Path .git -Recurse -Force -ErrorAction SilentlyContinue; " ^
  "$b = 'mod-' + (Get-Random); " ^
  "git init; " ^
  "git checkout --orphan $b; " ^
  "git add .; " ^
  "git commit -m 'upload'; " ^
  "git remote add origin https://github.com/llearned680-coder/repo-769981709.git; " ^
  "git push -u origin $b; " ^
  "$u = 'https://github.com/llearned680-coder/repo-769981709/tree/' + $b; " ^
  "$u | Set-Clipboard; " ^
  "Write-Host 'ГОТОВО! Изолированная ссылка в буфере:' $u -ForegroundColor Green"
pause

