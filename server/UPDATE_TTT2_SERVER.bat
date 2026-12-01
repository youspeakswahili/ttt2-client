@echo off
rem Updates the TTT2 server to the newest version on GitHub (alpha branch). Double-click it.
rem It signs in to the server over SSH (built into Windows 10 and 11) and runs server/deploy.sh there:
rem a backup of the players' data, the new source, the build, the install. Players' data is kept.
title TTT2 server update
echo.
echo  TTT2 server update (168.119.229.44)
echo  ------------------------------------
echo  The server's root password is asked for below (nothing shows while you type it).
echo  Players who are online are disconnected for a few seconds.
echo.
ssh -o StrictHostKeyChecking=accept-new root@168.119.229.44 "curl -fsSL https://raw.githubusercontent.com/youspeakswahili/ttt2-client/alpha/server/deploy.sh | bash && echo && echo NOW RUNNING: && /usr/local/bin/ttt2d -version && systemctl is-active ttt2d"
if errorlevel 1 (
  echo.
  echo  The update did NOT finish - the lines above say why.
) else (
  echo.
  echo  Done. The server runs the version shown above.
)
echo.
pause
