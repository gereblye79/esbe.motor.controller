# ESBE motorvezérlő

ESP8266-alapú motorvezérlő PlatformIO projekthez. A program DS18B20
hőmérséklet-érzékelőket, PID-szabályozást, PWM-kimenetet, webes kezelőfelületet,
MQTT-kommunikációt és OTA-frissítést használ.

## Előkészületek

- PlatformIO Core vagy a PlatformIO VS Code bővítmény.
- ESP8266 D1 mini kompatibilis vezérlő.
- A DS18B20 érzékelők adatvezetéke a D2 (GPIO4), a PWM-kimenet a D5 (GPIO14)
  lábra csatlakozik. A hardver csatlakoztatásakor a vezérelt eszköz előírásait
  is figyelembe kell venni.

## Helyi beállítások

Másold a `src/secrets.example.h` fájlt `src/secrets.h` néven, majd add meg benne
a Wi-Fi-, OTA- és MQTT-adatokat. A `secrets.h` fájlt a Git figyelmen kívül
hagyja; ne töltsd fel és ne oszd meg.

A `src/main.cpp` elején állíthatók az MQTT-kiszolgálók, portok és topicok.
A `platformio.ini` fájlban szükség szerint módosítsd a soros portot és az
OTA-cél IP-címét. Ezek a hálózati adatok a Gitbe kerülnek, ezért nyilvános
projektnél ellenőrizd, mit szeretnél közzétenni.

## Fordítás és feltöltés

PowerShellben, a projekt könyvtárából:

```powershell
pio run -e esp8266dev
pio run -e esp8266dev -t upload
pio device monitor -b 115200
```

Az első feltöltéshez csatlakoztasd a vezérlőt USB-n. A soros portot a
`platformio.ini` fájl `upload_port` és `monitor_port` beállításai határozzák meg.
A webes felület a vezérlő IP-címén, a 8080-as porton érhető el.

OTA-feltöltéshez a vezérlőnek futnia kell és elérhetőnek kell lennie a
hálózaton. A terminálban állítsd be ugyanazt az OTA-jelszót, amely a
`src/secrets.h` fájlban szerepel, majd indítsd a feltöltést:

```powershell
$securePassword = Read-Host "OTA-jelszó" -AsSecureString
$env:OTA_PASSWORD = [System.Net.NetworkCredential]::new("", $securePassword).Password
pio run -e esp8266dev-ota -t upload
```

A környezeti változó csak az adott PowerShell-folyamatban és az abból indított
folyamatokban érhető el. A VS Code OTA-feladatához indítsd a VS Code-ot egy
ilyen terminálból, vagy állítsd be a változót a VS Code indítása előtt.
Feltöltés után a változó a `Remove-Item Env:OTA_PASSWORD` paranccsal törölhető.

## Biztonság és Git

- Gitre feltöltés előtt ellenőrizd a módosításokat és az esetleges korábbi
  commitokat is. A `.gitignore` nem távolítja el a már követett fájlokat vagy a
  Git előzményeiben szereplő titkokat.
- Ha egy jelszó már nyilvánosságra került, változtasd meg. Az új OTA-jelszót
  a vezérlőre is fel kell tölteni.
- A titkok a lefordított firmware-be bekerülnek, ezért a firmware-fájlokat se
  oszd meg nyilvánosan.
