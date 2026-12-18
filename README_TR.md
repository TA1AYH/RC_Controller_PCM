# RC Controller PCM / ESP32-C3 BLE joystick

Bu PlatformIO örneği GPIO4'teki PCM1024 dijital bit akışını çözmeyi ve
kanalları BLE HID gamepad olarak bilgisayara göndermeyi hedefler. ESP32-C3
klasik Bluetooth desteklemediğinden bağlantı BLE'dir. Kod 150 µs bit süresi,
PCM1024 çerçeve/parite biçimi ve doğrudan PCM dijital çıkış varsayar; bu
uygulama gerçek 7C/PCM dijital kaydıyla henüz doğrulanmamıştır. **Trainer
soketinin PPM çıkışı ham PCM1024 değildir; PPM sinyali bu dekoderle çalışmaz.**

Kanal eşlemesi: HID X=CH2, Y=CH1 (ters), Z=CH4, RX=CH3, RY=CH5, RZ=CH6,
Slider 1=CH7 ve Slider 2=CH8. GPIO21, GPIO20, GPIO6 ve GPIO5 aktif LOW
düğmeler olarak gamepad'in ilk dört düğmesine atanır. PCM akışı 200 ms boyunca
geçerli çerçeve üretmezse eksenler ortaya alınır.

## Güvenlik ve bağlantı

- **Pervaneleri sökün**, motorları ve tehlikeli yükleri devreden ayırın. Yalnız
  masa üstü teşhis / simülatör amacıyla kullanın; uçuş veya gerçek araç kontrolü
  için kullanmayın. Kod geçerli PCM çerçevesi bulunamadığında nötr eksen gönderir.
- PCM dijital sinyalini alacağınız çıkışı ve GND'yi **kullandığınız dekoder/
  donanım için** dokümantasyon ve ölçümle belirleyin. Trainer soketinin PPM
  çıkışına bu PCM dekoderini bağlamayın.
- Önce osiloskopla sinyalin GND'ye göre minimum ve maksimum gerilimini ölçün.
  ESP32-C3 girişine negatif, 3,3 V üzeri veya bilinmeyen sinyal bağlamayın;
  5 V toleranslı olduğunu varsaymayın. Gerekiyorsa giriş empedansı, hız ve
  polariteye uygun 3,3 V mantık seviye dönüştürücü/buffer kullanın ve çıkışını
  ölçerek doğrulayın. Direnç bölücünün uygunluğu kaynak çıkışına bağlıdır.
- Güvenli elektriksel bağlantı doğrulandıktan sonra PCM dijital **sinyalini**
  GPIO4'e ve sinyal kaynağının **GND**'sini ESP32 GND'ye bağlayın. Besleme
  pinlerini birbirine bağlamayın. GPIO4'ün kartınızda erişilebilir ve başka
  donanım tarafından kullanılmıyor olduğunu doğrulayın.
- Kartı uygun USB bağlantısıyla besleyin. Kaynakların ortak topraklanması güvenli
  değilse veya emin değilseniz bağlantıyı yapmayın; nitelikli yardım alın.

## Yükleme

1. VS Code içinde PlatformIO eklentisini kurun ve bu klasörü proje olarak açın.
   `esp32-c3-devkitm-1` başlangıç kart tanımıdır; Mini kartınızın flash ve
   bağlantı özellikleri farklıysa uygun tanımı seçin.
2. ESP32-C3 Mini'yi USB'ye takın; PlatformIO **Build**, ardından **Upload**
   çalıştırın. Port otomatik bulunmazsa `upload_port = COM...` ekleyin. Bazı
   kartlar için yüklemede BOOT tuşuna basılı tutmak gerekir.
3. Eski Bluetooth kaydını kaldırıp **RC Controller** aygıtını eşleştirin.
   Gamepad'i Windows'ta `joy.cpl`, Linux'ta bir joystick testiyle deneyin.
   Üç firmware aynı adı kullandığından birden fazla kartı ayırt etmek zor
   olabilir; kartları tek tek eşleştirip cihaz adreslerini kontrol edin.
4. Seri Monitör'deki `PCM` satırlarını kontrol edin. `edges` değişiyor ama
   `sync=0` kalıyorsa girişte beklenen 2.7 ms senkron darbesi görülmüyor;
   `sync` artıp `ok=0` kalıyorsa frame başlığı, sembol veya ECC doğrulaması
   başarısızdır. Bu sayaçlar protokolün doğrulandığı anlamına gelmez.
5. Seri çıktısını açıp kapatmak için `platformio.ini` içindeki
   `-DDEBUG_SERIAL=1` değerini `1` (açık) veya `0` (kapalı) yapıp yeniden
   derleyin ve yükleyin. Kapalıyken firmware `Serial.begin()` çağırmaz ve
   tanılama çıktısı üretmez.

## Kalibrasyon ve sınırlamalar

- Kod PCM senkronunu 18 bitlik, 150 µs bitlerden oluşan run olarak arar ve
  çerçeve kimliği, 10-to-6 sembolleri ve paket ECC'sini denetler. Geçersiz
  paket içeren çerçeve eksen güncellemez.
- İlk denemeyi bilgisayardaki gamepad test ekranında, fiziksel yükler ayrıyken
  yapın. Hareket yönleri veya kanal sırası kullandığınız modelde farklıysa
  `updateGamepad()` içindeki kanal eşlemesini değiştirin.
- `kAxisCalibrations` içinde PCM ham kanal uçları ve merkezleri tanımlanır.
  Ölçekleme her ekseni ayrı olarak `-32767` / `+32767` aralığına ve mevcut
  görünür merkez değerine dönüştürür.
- Bu örnek gerçek donanım dalga biçimiyle test edilmemiştir. Seviye, polarite,
  sembol sırası veya frame yapısı farklıysa geçerli çerçeve alamaz; bu durumda
  osiloskop/logic analyzer ham kaydıyla dekoderi uyarlayın. Failsafe yalnızca
  BLE gamepad eksenlerini ortaya alır; gerçek uçuş kontrolü için güvenlik
  garantisi değildir.
- `BUZZER_PIN` kurulumda sessiz seviyeye alınır. Varsayılan devre aktif-yüksek
  kabul edilmiştir; buzzer hâlâ ötüyorsa devre aktif-düşük olabilir, bu durumda
  `BUZZER_ACTIVE_LOW` değerini `true` yapın. `BATTERY_ADC_PIN`,
  `BATTERY_ENABLE_PIN` ve `GPIO9_MONITOR_PIN` tanımları korunmuştur ancak bu
  örnekte kullanılmaz.

- [ESP32-C3 Bluetooth LE belgesi](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-guides/ble/overview.html):
  C3 BLE destekler, klasik Bluetooth desteklemez.
- [PlatformIO kart tanımı](https://docs.platformio.org/en/latest/boards/espressif32/esp32-c3-devkitm-1.html)
  örnek kart ve yükleme ayarlarını açıklar.

Gerçek donanım, trainer gerilimi, kayıt bütünlüğü ve sinyal biçimi bu projede
doğrulanmadı. Joystick aşamasına geçmek için gerçek kayıtlarla protokol,
kanallar, geçerli çerçeve kontrolü ve sinyal kaybında güvenli davranış ayrıca
doğrulanmalıdır.
