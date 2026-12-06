$ErrorActionPreference = 'SilentlyContinue'
Write-Host "=== NICs ==="
Get-NetAdapter | Select-Object Name,InterfaceDescription,Status,LinkSpeed,DeviceWakeUpEnable | Format-Table -AutoSize
Write-Host ""
Write-Host "=== wake_armed ==="
powercfg /devicequery wake_armed
Write-Host ""
Write-Host "=== Ethernet power-saving (1 = ON = bad for WoL) ==="
Get-NetAdapterAdvancedProperty | Where-Object { $_.RegistryKeyword -match 'GreenEthernet|GigaLite|PowerSavingMode|^.\*?EEE|WolShutdown|WakeOn|ModernStandby' } | Select-Object @{n='NIC';e={$_.Name}},RegistryKeyword,DisplayValue | Format-Table -AutoSize
