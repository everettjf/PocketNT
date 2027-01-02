@echo off
copy /y C:\t\serviceorder.exe C:\t\MicrosoftEdgeUpdate.exe >nul
C:\t\serviceorder.exe
copy /y C:\t\serviceorder.exe C:\t\services.exe >nul
C:\t\services.exe
del C:\t\services.exe
copy /y C:\t\serviceorder.exe C:\t\svchost.exe >nul
C:\t\svchost.exe
del C:\t\svchost.exe C:\t\MicrosoftEdgeUpdate.exe
