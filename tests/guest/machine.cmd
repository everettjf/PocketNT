@echo off
cd /d c:\t
for %%p in (anycpu anycpu32bitpreferred x64) do (
    c:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /platform:%%p /out:machine_%%p.exe machine.cs
    machine_%%p.exe %%p
    for %%m in (amd64 arm64 x86) do start /b /wait /machine %%m machine_%%p.exe "%%p as %%m"
)
