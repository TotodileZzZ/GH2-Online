@echo off
rem Open the online launcher (configures [online] and starts the game).
setlocal
set PY=python
where py >nul 2>nul && set PY=py -3
%PY% "%~dp0..\tools\online_launcher.py" %*
