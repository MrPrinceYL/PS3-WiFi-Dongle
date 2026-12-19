<#
.SYNOPSIS
  PS3 Wi-Fi bridge on Windows: Internet Connection Sharing (ICS) from the USB Wi-Fi adapter to the LAN port the PS3 is plugged into.

.EXAMPLE
  .\PS3-Bridge.ps1 -Action Identify                        # read out the USB Wi-Fi adapter (VID/PID, chipset, capabilities)
  .\PS3-Bridge.ps1 -Action Enable -Wlan "Wi-Fi 2" -Lan "Ethernet"   # sharing on (administrator)
  .\PS3-Bridge.ps1 -Action Status
  .\PS3-Bridge.ps1 -Action Disable                         # sharing off, original state (administrator)
#>
param(
  [Parameter(Mandatory)][ValidateSet('Identify','Enable','Disable','Status')][string]$Action,
  [string]$Wlan,   # name of the USB Wi-Fi adapter ("Name" column of Get-NetAdapter)
  [string]$Lan     # name of the LAN adapter the PS3 cable is plugged into
)
$ErrorActionPreference = 'Stop'

# Known USB Wi-Fi chipsets -> Linux driver (for the Pi variant). Only a hint, see docs/04.
$Chips = @{
  '0BDA:8179'='Realtek RTL8188EUS | Linux: r8188eu / rtl8xxxu'
  '0BDA:0179'='Realtek RTL8188ETV | Linux: r8188eu / rtl8xxxu'
  '0BDA:8176'='Realtek RTL8188CUS | Linux: rtl8xxxu / rtl8192cu'
  '0BDA:8178'='Realtek RTL8192CU  | Linux: rtl8xxxu / rtl8192cu'
  '0BDA:F179'='Realtek RTL8188FU  | Linux: rtl8xxxu (kernel 6.2+)'
  '0BDA:818B'='Realtek RTL8192EU  | Linux: rtl8xxxu'
  '0BDA:B812'='Realtek RTL8812BU  | Linux: rtw88_8822bu (kernel 6.2+)'
  '0BDA:C811'='Realtek RTL8811CU  | Linux: rtw88_8821cu (kernel 6.2+)'
  '0BDA:8812'='Realtek RTL8812AU  | Linux: external driver only (morrownr/8812au)'
  '2357:010C'='TP-Link TL-WN722N v2/v3 (RTL8188EUS) | Linux: r8188eu / rtl8xxxu'
  '2357:0109'='TP-Link TL-WN823N v2 (RTL8192EU) | Linux: rtl8xxxu'
  '2357:0138'='TP-Link Archer T3U (RTL8812BU) | Linux: rtw88_8822bu (kernel 6.2+)'
  '148F:5370'='Ralink RT5370 | Linux: rt2800usb'
  '148F:5372'='Ralink RT5372 | Linux: rt2800usb'
  '148F:3070'='Ralink RT3070 | Linux: rt2800usb'
  '148F:7601'='MediaTek MT7601U | Linux: mt7601u'
  '0E8D:7612'='MediaTek MT7612U | Linux: mt76x2u'
  '0E8D:7961'='MediaTek MT7921AU | Linux: mt7921u'
  '0CF3:9271'='Atheros AR9271 | Linux: ath9k_htc'
  '0CF3:7015'='Atheros AR7010 | Linux: ath9k_htc'
}
$Vendors = @{ '0BDA'='Realtek'; '148F'='Ralink/MediaTek'; '0E8D'='MediaTek'; '0CF3'='Qualcomm Atheros'; '2357'='TP-Link';
              '0846'='Netgear'; '0B05'='ASUS'; '7392'='Edimax'; '057C'='AVM (FRITZ!WLAN)'; '2001'='D-Link'; '13B1'='Linksys' }

function Assert-Admin {
  $id = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
  if (-not $id.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Please start PowerShell as administrator.' }
}

function Get-UsbWlan {
  Get-NetAdapter -Physical | Where-Object { $_.PnPDeviceID -like 'USB\*' -and $_.NdisPhysicalMedium -eq 9 }  # 9 = Native 802.11
}

function Invoke-Identify {
  $usb = @(Get-UsbWlan)
  if (-not $usb) {
    Write-Host 'No USB Wi-Fi adapter with an active driver found.' -ForegroundColor Yellow
    # Adapter plugged in but no driver? Then it shows up as an unknown USB device.
    Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like 'USB\VID_*' -and $_.Status -ne 'OK' } |
      Select-Object Status, FriendlyName, InstanceId | Format-Table -AutoSize
    return
  }
  foreach ($a in $usb) {
    $m = [regex]::Match($a.PnPDeviceID, 'VID_([0-9A-F]{4})&PID_([0-9A-F]{4})')
    $key = "$($m.Groups[1].Value):$($m.Groups[2].Value)"
    $hw = Get-PnpDeviceProperty -InstanceId $a.PnPDeviceID -KeyName 'DEVPKEY_Device_DriverInfPath','DEVPKEY_Device_DriverVersion','DEVPKEY_Device_Manufacturer' -ErrorAction SilentlyContinue
    $prop = @{}; $hw | ForEach-Object { $prop[$_.KeyName] = $_.Data }
    # USB class/interface of the device (parent node if the network interface is a USB interface of a composite device)
    $compat = (Get-PnpDeviceProperty -InstanceId $a.PnPDeviceID -KeyName 'DEVPKEY_Device_CompatibleIds' -ErrorAction SilentlyContinue).Data
    [pscustomobject]@{
      Name          = $a.Name
      Description   = $a.InterfaceDescription
      'VID:PID'     = $key
      Manufacturer  = ($Vendors[$m.Groups[1].Value], $prop['DEVPKEY_Device_Manufacturer'] | Where-Object { $_ })[0]
      Chipset       = $(if ($Chips[$key]) { $Chips[$key] } else { 'not in the table -> look up the VID:PID online or run "check" on the Pi' })
      'USB class'   = ($compat -join ', ')
      Driver        = "$($prop['DEVPKEY_Device_DriverInfPath']) v$($prop['DEVPKEY_Device_DriverVersion'])"
      MAC           = $a.MacAddress
      Status        = $a.Status
    } | Format-List | Out-Host
  }
  Write-Host '== Wi-Fi capabilities reported by the driver (radio types, authentication, ciphers) ==' -ForegroundColor Cyan
  netsh wlan show drivers
}

function Get-Ics {
  $sh = New-Object -ComObject HNetCfg.HNetShare
  foreach ($c in $sh.EnumEveryConnection) {
    $p = $sh.NetConnectionProps.Invoke($c)
    [pscustomobject]@{ Name = $p.Name; Cfg = $sh.INetSharingConfigurationForINetConnection.Invoke($c) }
  }
}

function Invoke-Enable {
  Assert-Admin
  if (-not $Wlan) { $u = @(Get-UsbWlan); if ($u.Count -eq 1) { $script:Wlan = $u[0].Name } else { throw 'USB Wi-Fi adapter ambiguous: pass -Wlan "<Name>" (see -Action Identify).' } }
  if (-not $Lan) { throw 'Specify the LAN port to the PS3: -Lan "<Name>" (Get-NetAdapter shows the names).' }
  if ($Wlan -eq $Lan) { throw 'Wi-Fi and LAN must be different adapters.' }
  $all = @(Get-Ics)
  $pub = $all | Where-Object Name -eq $Wlan; $priv = $all | Where-Object Name -eq $Lan
  if (-not $pub)  { throw "Adapter '$Wlan' not found." }
  if (-not $priv) { throw "Adapter '$Lan' not found." }
  # ICS allows only one sharing at a time: turn all others off first
  $all | Where-Object { $_.Cfg.SharingEnabled } | ForEach-Object { $_.Cfg.DisableSharing() }
  $pub.Cfg.EnableSharing(0)    # 0 = public (Internet source)
  $priv.Cfg.EnableSharing(1)   # 1 = private (PS3 side, gets 192.168.137.1 + DHCP)
  # keep sharing after a reboot (official Microsoft switch for ICS)
  New-ItemProperty -Path 'HKLM:\Software\Microsoft\Windows\CurrentVersion\SharedAccess' -Name EnableRebootPersistConnection -PropertyType DWord -Value 1 -Force | Out-Null
  Set-Service SharedAccess -StartupType Automatic
  Write-Host "Sharing active: '$Wlan' -> '$Lan'. On the PS3: Internet Connection Settings > Easy > Wired Connection." -ForegroundColor Green
}

function Invoke-Disable {
  Assert-Admin
  Get-Ics | Where-Object { $_.Cfg.SharingEnabled } | ForEach-Object { $_.Cfg.DisableSharing(); Write-Host "Sharing stopped: $($_.Name)" }
  Remove-ItemProperty -Path 'HKLM:\Software\Microsoft\Windows\CurrentVersion\SharedAccess' -Name EnableRebootPersistConnection -ErrorAction SilentlyContinue
  Set-Service SharedAccess -StartupType Manual
  Write-Host 'Original state restored.' -ForegroundColor Green
}

function Invoke-Status {
  Get-Ics | ForEach-Object {
    [pscustomobject]@{ Adapter = $_.Name; Sharing = $(if (-not $_.Cfg.SharingEnabled) { '-' } elseif ($_.Cfg.SharingConnectionType -eq 0) { 'public (source)' } else { 'private (PS3)' }) }
  } | Format-Table -AutoSize
  Get-NetAdapter | Where-Object Status -eq 'Up' | Select-Object Name, InterfaceDescription, LinkSpeed | Format-Table -AutoSize
  netsh wlan show interfaces | Select-String -Pattern 'Name|SSID|Signal|Status|Kanal|Channel|Empfangsrate|Receive rate'
  $ps3 = Get-NetNeighbor -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -like '192.168.137.*' -and $_.IPAddress -ne '192.168.137.1' -and $_.State -in 'Reachable','Stale' }
  if ($ps3) { Write-Host 'Devices on the PS3 port:'; $ps3 | Select-Object IPAddress, LinkLayerAddress | Format-Table -AutoSize }
}

switch ($Action) {
  'Identify' { Invoke-Identify }
  'Enable'   { Invoke-Enable }
  'Disable'  { Invoke-Disable }
  'Status'   { Invoke-Status }
}
