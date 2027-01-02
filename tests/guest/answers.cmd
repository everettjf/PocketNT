@echo off
rem What programs are told about sockets, jobs, processes, memory and window classes (src\answers.cpp), and how
rem services share processes.
C:\t\answers.exe
reg query HKLM\SYSTEM\CurrentControlSet\Services\netprofm /v ImagePath | find "svchost"
reg query HKLM\SYSTEM\CurrentControlSet\Control /v SvcHostSplitThresholdInKB | find "REG_DWORD"
rem Others need it, too: it may run already, or be about to.
net start BrokerInfrastructure >nul 2>&1
for /l %%i in (1,1,10) do sc query BrokerInfrastructure | find "RUNNING" >nul || ping -n 2 127.0.0.1 >nul
sc query BrokerInfrastructure | find "RUNNING"
rem Office signs in without the account broker, a packaged app that does not run here (kernel/src/registry.cpp).
reg query HKCU\Software\Microsoft\Office\16.0\Common\ExperimentEcs\Overrides | find "DisableBrokerForOneAuth"
