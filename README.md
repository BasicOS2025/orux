# Orux / BasicOS

Orux, BasicOS için C ve x86 assembly ile sıfırdan yazılmış bağımsız çekirdektir. GNU GRUB, Multiboot2 üzerinden 32 bit x86 veya 64 bit x86_64 çekirdeğini başlatır. İki çekirdek aynı kurulum ISO'sunda ve kurulan diskte bulunur. 32 bit işlemcide GRUB otomatik olarak 32 bit seçeneğini seçer.

## Derleme ve çalıştırma

Debian tabanlı bir derleme makinesinde gereken araçlar:

```sh
sudo apt-get install build-essential binutils python3-pil fonts-dejavu-core libxkbcommon0 xkb-data \
  grub-common grub-pc-bin grub-efi-amd64-bin grub-efi-ia32-bin xorriso mtools qemu-system-x86
make -j"$(nproc)"
make verify
make run
```

`build/BasicOS.iso` kurulum imajıdır. Kurulum ekranında arayüz dilini ve klavye düzenini ayrı ayrı seçin. Ağ adımında Ethernet DHCP veya çevrimdışı kurulum seçilebilir. Yerel kullanıcı adı, kullanıcı parolası ve ayrı sudo parolası isteğe bağlıdır. Ardından kurulum ekranındaki diski inceleyin ve **Diske kur** düğmesiyle onaylayın. Kurulum, UEFI önyükleyicisi için 8 MiB FAT bölümü ve çekirdek, sistem modülleri ile kullanıcı dosyaları için 1015 MiB exFAT bölümü oluşturur. BIOS için GRUB’un ilk aşaması MBR ve ayrılmış sektörlerdedir. Diskler arasında **Önceki** ve **Sonraki** düğmeleriyle veya N ve P tuşlarıyla geçebilirsiniz. En az 1 GiB kapasiteli bir aygıt seçin. Bölüm tablosu bulunan disklerde **Biçimlendir** seçeneğini F tuşuyla açabilirsiniz. **Diske kur** seçilen diskin bölüm tablosunu ve dosya sistemlerini değiştirir. Bu işlem veri kaybına neden olur. Hızlı biçimlendirme güvenli veri silme işlemi sağlamaz. Önce boş bir QEMU imajında deneyin.

Kurulum bitince ISO'yu çıkarın veya QEMU'yu kapatıp `make run-installed` komutunu çalıştırın. Dil ve klavye seçimi diskteki GRUB yapılandırmasında saklanır. Ağ, hesap ve masaüstü ayarları kurulu diskte ayrı bir yapılandırma kaydında tutulur. `make run32` 32 bit işlemciyle aynı kurucuyu açar. QEMU BIOS testleri 64 MiB, x86_64 UEFI testleri 256 MiB ayrılmış konuk RAM kullanır.

### Kendi program dosyalarını ekleme

QEMU kapalıyken kurulan diskin ikinci bölümünü ana işletim sisteminde exFAT olarak bağlayıp `/apps` dizinine dosya kopyalayın. Varsayılan ham disk imajında bu bölüm 9 MiB uzaklıkta başlar. Önceki FAT16 kurulumlarında dosyalar kendi disk biçiminde kalır. Kurucu bu diskleri otomatik olarak dönüştürmez.

Diskten açtıktan sonra **Dosyalar** uygulamasında bir `.exe` veya `.deb` seçin. **Uyumluluk** penceresi yürütme çıktısını veya paket kurulumunun sonucunu gösterir. Dosyalar sonraki açılışlarda da diskte kalır. Desteklenen `.deb` paketleri `/apps/Packages` altında saklanır ve sonraki açılışta yeniden yüklenir. Dosyalar, kurulu diskin `/apps` alanında klasör açma ve oluşturma, ad değiştirme, dosya kopyalama ve yapıştırma, dosyaları Çöp Kutusu’na taşıma ve boş klasör silme işlemlerini destekler. Bir dosyayı seçip **Masaüstüne taşı** düğmesine basın. Masaüstünün sağında ilk altı öğe görünür, Dosyalar’daki **Masaüstü** düğmesi klasörü açar. **Çöp Kutusu** içinde **Geri yükle** seçili dosyayı `/apps` dizinine taşır. Aynı adda dosya varsa üzerine yazılmaz. Dosya adına tıklamak varsayılan olarak dosyayı açar. **Ayarlar → Dosyalar** bölümünde **Tek tıklamayla aç** seçeneğini kapatırsanız, `.exe` ve `.deb` tıklamayla seçilir ve **Aç** düğmesiyle veya Enter ile açılır. Satırın solundaki kutu, dosyayı araç çubuğu işlemleri için seçer. Örnekler, sistemle gelen dosyaları açar. Disk ekranında ilk 64 öğe listelenir ve küçük dosyalar için 2 MiB ortak arabellek kullanılır. Daha büyük DEB arşivleri, açılmış paket içeriği ve kurulu program listesi kullanılabilir RAM’den yer alır. PE yürütücüsü bölüm verilerini doğrudan diskten okur ve image boyutuna göre kullanılabilir RAM ayırır. Dosya işlemleri 63 UTF-8 baytına kadar uzun dosya adlarını destekler. Eski FAT16 bölümünde adlandırmada kullanılan Unicode karakterleri temel çok dilli düzlemle sınırlıdır.

### Windows kurulum örneği

**Dosyalar → Örnekler → setup.exe** içindeki Win32 örneği `/apps/Winapps/Demo/Welcome.exe` dosyasını oluşturur. Ardından Dosyalar uygulamasında disk görünümüne dönüp **Winapps → Demo → Welcome.exe** yolundan çalıştırabilirsiniz. Desteklenen `setup.exe` programlarının dosya yazma işlemleri bu alanla sınırlıdır. Küçük kurucular için `CreateDirectoryA`, `CreateFileA`, `WriteFile` ve `CloseHandle` uygulanır. Bu uygulama aynı anda tek açık kurulum dosyasını ve dosya başına 64 KiB veriyi destekler. MSI paketleri ve genel Windows kurucuları için ek Windows API desteği gerekir.

## Masaüstü ve komutlar

| Kısayol veya komut | İşlev |
| --- | --- |
| F1 / F2 / F3 / F4 / F5 | Terminal, Basic Web, Dosyalar, Ayarlar, Uyumluluk |
| Esc | Açık menüyü veya iletişim kutusunu kapat, ardından masaüstüne dön |
| Süper tuşu, oklar, Enter | Başlat menüsünü aç, uygulama ara veya seç |
| F10, oklar, Enter | Üst menüyü aç, gezin ve seç |
| `help`, `uname`, `free`, `ls`, `pwd`, `echo`, `cat` | Yerleşik terminal komutları |
| `apt update`, `apt list`, `apt install hello` | disk deposunu listele ve örnek paketi kur |
| `dpkg -i hello.deb`, `hello` | Paketi dosyadan kur ve içindeki Linux ELF örneğini çalıştır |
| `run hello32.exe`, `run hello64.exe` | Örnek Windows PE32 ve PE32+ konsol programlarını çalıştır |
| `ping <hedef>`, `ip`, `drivers` | Hazır gelen ağ ve donanım komutları |
| `sudo <komut>`, `lock` | Korumalı komutu çalıştır veya ekranı kilitle |
| `run mines.exe` | 32 bit Win32 konsol oyunu. Satır ve sütun numarasını art arda yazın. 11 ilk kareyi açar, Q oyundan çıkar. |
| `cpp-demo` | Birlikte gelen freestanding C++ konsol programını çalıştır |
| `rng` | VirtIO RNG aygıtından 16 rastgele bayt oku |
| `web file:basicos.html`, `web http://10.0.2.2:8000/` | Yerel belge veya HTTP sayfası aç. İkinci adres için QEMU ana makinesinde 8000 portunda HTTP sunucusu gerekir. |

Üst çubukta BasicOS simgesi, etkin uygulamanın menüsü, Görünüm, Pencere, Yardım ve Ağ bulunur. Üst çubuktaki veya Dosyalar’daki Ağ düğmesi doğrudan **Ayarlar → Ağ** bölümüne gider. Buradan IPv4 adresini ve ağ aygıtlarını görebilir, DHCP’yi sınayabilirsiniz. Etkin uygulamanın menüsü, yüzen Dock ve alt soldaki Başlat menüsü beş yerleşik uygulamayı açar. Başlat menüsünde ad yazarak uygulama arayabilirsiniz. Pencerenin sağ üstündeki düğmeler pencereyi küçültür, genişletir veya kapatır. Basic Web'in adresini Tab ile ya da kutuya tıklayarak temizleyin ve Enter veya Git ile açın. Oklar veya Page Up/Page Down sayfayı kaydırır. GRUB seri konsolu ve terminal COM1 üzerinden kullanılabilir. Masaüstü PS/2 ve desteklenen USB HID klavye ve fare girişini destekler.

Ayarlar'da pencere temasını, duvar kâğıdını, masaüstü widget'larını ve saat biçimini değiştirebilirsiniz. Hakkında bölümünde işlemci modeli, mimari, RAM, disk kapasitesi ve depolama arabirimi, açılış türü ve ekran sürücüsü gösterilir. Donanım bölümü ağ ve aygıt durumlarını listeler. Tab ve ok tuşları odak değiştirir, Enter veya Boşluk seçimi uygular. Ayarlar diske kaydedilir ve sonraki açılışlarda geri yüklenir.

### Hesap ve kilit ekranı

**Ayarlar → Hesap** bölümünden yerel kullanıcı adını ve parolaları güncelleyebilirsiniz. Kullanıcı parolası seçildiyse diskten açılış kilit ekranıyla başlar. Başlat menüsünden veya `lock` komutuyla ekranı yeniden kilitleyebilirsiniz. Sudo parolası paket kurulumlarını ve terminalden yeniden başlatmayı korur. Ayrı bir sudo parolası yoksa bu işler için kullanıcı parolası kullanılır. Parolalar diskte tuzlu PBKDF2-HMAC-SHA256 özetleri olarak saklanır. Bunlar BasicOS arayüzünün ve yerleşik komutların parola denetimleridir. Sistem tek yerel hesapla çalışır ve Unix süreç yetkilendirmesi veya disk şifrelemesi içermez.

## Dil ve klavye

Kurulum ve ana arayüz 13 dil içerir. Türkçe, İngilizce, Almanca, İspanyolca, Fransızca, İtalyanca, Portekizce, Hollandaca, Lehçe, Romence, Rusça, Ukraynaca ve Yunanca seçilebilir. Çevirisi bulunmayan metinler İngilizce gösterilir. Kurulumda 24 klavye düzeni vardır. Tuş tabloları derleme sırasında sistemin XKB verisinden üretilir. Shift ve AltGr desteklenir. Birleşik tuş dizileri yerine ölü tuşlar tek başına aksan karakterini girer.

## Uyumluluk kapsamı

- **Linux sürücüsü.** Linux v6.12'nin VirtIO RNG sürücüsü aynen derlenir. Orux, bu sürücünün ihtiyaç duyduğu küçük bir Linux API katmanını ve eski VirtIO PCI taşımasını sağlar. Genel Linux `.ko` modül yükleme desteği bu sürümün dışında.
- **Linux komutları ve paketleri.** Paket aracı yerel bir Orux uygulamasıdır. `data.tar` ve `data.tar.xz` içindeki normal `usr/bin` dosyalarını RAM'de erişilebilir kılar. Kurucu, `opt/` altındaki normal dosyaları exFAT sistem bölümüne özgün dizin yollarıyla yazar. Debian ağ depoları, bağımlılık çözümleme ve kurulum betikleri bu sürümün dışında. ELF yorumlayıcısı statik x86/x86_64 programlarını ve x86_64 dinamik yükleyicisini çalıştırabilir. Dinamik yükleyicinin kullandığı Linux çağrıları ve talimatlarının yalnızca bir bölümü uygulanmıştır.
- **Windows programları.** Orux, PE32 ve PE32+ konsol programları için sınırlı bir x86 yorumlayıcısı ve Win32 içe aktarım katmanı sağlar. Belirli `kernel32`, `kernelbase`, `msvcrt`, `ucrtbase`, `ntdll` ve API seti sembollerini tanır. Wine 10.0'dan uyarlanan `memchr`, `memcmp`, `memmove`, `strcmp`, `strncmp` ve `strnlen` fonksiyonları bu katmanda çalışır. `ADVAPI32.dll` için SID ve ACL işlevleri, geçici Windows kayıt defteri açma/oluşturma/değer okuma-yazma ve VirtIO RNG üzerinden `SystemFunction036` sağlanır. Kayıt defteri aynı program çalışırken geçerlidir ve BasicOS ayarlarından bağımsızdır. Windows erişim belirteci işlevleri konuk programda belirteç açma, çoğaltma, sorgulama, grup üyeliği ve ayrıcalık değişikliklerini destekler. Konuk belirteçleri BasicOS kullanıcı yetkilerini değiştiremez. Windows hizmet yöneticisi çağrıları konuk program içinde hizmet kaydı oluşturma, açma, yapılandırma, sorgulama ve silmeyi destekler. Bu kayıtlar program çıkınca silinir. Hizmet başlatma ve kalıcı hizmet yönetimi için süreç desteği gerekir. PE yükleyicisi programla aynı klasördeki DLL’leri statik içe aktarımlarla bulur. Aynı mimarideki DLL’lerde isim ve ordinal ile dışa aktarım çözümlemeyi, PE32 HIGHLOW ve PE32+ DIR64 yeniden yerleştirmelerini ve DLL bağımlılıklarının kendi statik içe aktarımlarını destekler. Aynı klasördeki başlangıç yordamı gerektirmeyen DLL’ler `LoadLibrary` ile açılabilir ve `GetProcAddress` ile çağrılabilir. DLL başlangıç yordamları, PE TLS geri çağrıları ve yönlendirilmiş dışa aktarımlar ek destek gerektirir. `VERSION.dll` çağrıları geçerli klasördeki PE sürüm kaynaklarından dosya sürümü ve dize bilgisi okuyabilir. SRW kilitleri, iş parçacığına özgü Win32 TLS yuvaları, kritik bölgeler, olaylar ve semaforlar tek konuk iş parçacığı üzerinde çalışır. Vektörlü istisna işleyicileri yazılımsal istisnaları ve kesme noktalarını yakalayabilir. İç içe istisnalar ve SEH yığın açma ek destek gerektirir. Uyumluluk penceresi ilk desteklenmeyen sembolü ve eksik içe aktarım sayısını gösterir. Wine'ın tam çalışma zamanı, genel Win32 grafik arayüzü, .NET ve Visual C++ Redistributable desteği bu sürümün dışında.
- **Windows dosya yolları.** Kurulu exFAT sistemde konuk sürücü `C:\` BasicOS uygulama dizinine karşılık gelir. Windows uygulamaları çalışma dizinini değiştirebilir, klasör oluşturabilir, dosya okuyabilir, kapanmış dosyaları ve boş klasörleri silebilir. Normal dosya açma salt okunurdur. `setup.exe` için Winapps yazma yolu ayrı çalışır.
- **Windows bellek eşlemeleri.** exFAT dosyaları salt okunur olarak belleğe eşlenebilir. Konuk süreç içinde RAM destekli eşlemelerin birden çok görünümü aynı veriyi paylaşır. Görünümler eşleme tanıtıcısı kapandıktan sonra da geçerlidir ve `UnmapViewOfFile` ile kaldırılır. Diske yazılabilir eşlemeler, yazarken kopyalama ve süreçler arası eşlemeler ek destek gerektirir.
- **Windows G/Ç tamamlama kuyrukları.** Konuk süreç el ile paket gönderebilir veya bir kuyruğu eşzamansız adlandırılmış kanala bağlayabilir. Bağlantı, veri aktarımı ve iptal sonuçları işlem anahtarı ve bayt sayısıyla kuyruktan alınabilir. Bekleyen kuyruk çağrılarının başka bir konuk iş parçacığında sürdürülmesi iş parçacığı zamanlaması gerektirir.
- **Windows iş nesneleri ve mutex’ler.** Konuk süreç bir iş nesnesine atanabilir. Üyelik, süreç kimliği ve desteklenen sınırlar sorgulanabilir. Bir iş nesnesi G/Ç kuyruğuna yeni süreç bildirimi gönderebilir. Son tanıtıcı kapanınca sonlandırma seçeneği konuk süreci sonlandırır. Mutex, aynı konuk iş parçacığının iç içe edinimlerini sayar. Birden çok süreç ve iş parçacığı için ortak sahiplik ve zamanlama desteği gerekir.
- **Windows alt süreçleri.** `CreateProcessW` kurulu exFAT diskten bir PE programını ayrı konuk belleğinde başlatabilir. Alt süreç komut satırını ve çalışma dizinini alır. Ana süreç, bekleme çağrısıyla çalışmaya hazır alt sürece yürütme sırası verir ve çıkış kodunu sorgulayabilir. Aynı anda bir alt süreç yürütmeye hazır veya askıda kalabilir. `CreateRemoteThread`, bu konuk alt süreçte yüklü PE kodundan iş parçacığı başlatabilir. Alt süreç, devredilebilir salt okunur exFAT dosya tanıtıcılarını devralabilir. Ana süreç aktarılacak tanıtıcıları bir listeyle seçebilir. İki süreç aynı dosya konumunu paylaşır ve kendi tanıtıcılarını ayrı ayrı kapatabilir.
- **Windows iş parçacıkları.** `CreateThread` aynı konuk süreçte ayrı yığın, TLS değerleri ve hata durumu sağlar. Bekleme ve `SwitchToThread` çağrıları hazır iş parçacığına yürütme sırası verir. İş parçacığı çıkınca kodu sorgulanabilir. İş parçacığının kendi çağrısı içinde bekleyip daha sonra sürdürülmesi ek zamanlama desteği gerektirir.
- **Ağ.** Realtek RTL8139 ve Intel 82540EM sürücüleri IPv4, DHCP, ARP, DNS, ICMP yankısı ve basit TCP sağlar. DHCP başarısız olursa yalnızca QEMU ağı algılandığında varsayılan adresler kullanılır. **Ayarlar → Ağ** üzerinden Ethernet açılabilir, çevrimdışı moda geçilebilir ve DHCP sınanabilir.
- **USB, ekran, Wi-Fi ve Bluetooth.** USB UHCI kök bağlantı noktalarında HID klavye ve fare çalışır. QEMU BGA ekran modu doğrudan ayarlanır, diğer durumlarda GRUB görüntü belleği kullanılır. Kablosuz PCI ağ denetleyicileri ve Bluetooth denetleyicileri için algılama eklenmiştir. USB Bluetooth için HCI sürüm sorgusu vardır. Wi-Fi bağlantısı, Bluetooth eşleştirme, USB depolama, xHCI ve GPU hızlandırma bu sürümün dışında.
- **Basic Web.** IPv4, HTTP/1.0, HTTP yönlendirmeleri ve metin olarak temel HTML görüntüleme içerir. Adrese alan adı ya da IP adresi yazarak HTTP ile bağlanabilirsiniz. Geçmiş son on başarılı HTTP adresini kurulu diskte saklar. **İndir** etkin HTTP adresindeki dosyayı parça parça `/apps/Downloads` dizinine yazar. İndirme boyutunu boş disk alanı belirler. Tamamlanmayan indirmeler listede görünmez. **İndirilenler** bu klasörü Dosyalar’da açar. JavaScript ve CSS işlenmez. `tools/live-preview.py` ile QEMU çalıştırılırken kimlik bilgisi içermeyen bir HTTP_PROXY tanımlıysa Basic Web HTTPS adreslerini de açar. TLS bağlantısını ve sertifika doğrulamasını ana makinedeki `tools/guest_proxy.py` yapar. Sanal makine ile yerel ağ geçidi arasındaki trafik açık metindir. Bu özellik doğrudan donanımda veya Chrome içinde TLS desteği sağlamaz.

- **Saat.** `time` yerel saati, `time UTC` sıfır farkını, `time UTC+03:00` Türkiye saatini seçer. Saat farkı 15 dakikalık adımlarla diskte saklanır. `time sync` açılışta da yapılan time.windows.com NTP sorgusunu tekrarlar. Yanıt alınamazsa QEMU ağ geçidinin UTC saati, o da yoksa donanım saati kullanılır.
- **Depolama.** exFAT ve eski FAT16 kurulumları 512 bayt mantıksal sektörlü birincil ATA/IDE, ilk AHCI denetleyicisinin SATA diskleri ve ilk NVMe denetleyicisinin ilk ad alanı üzerinde kullanılabilir. NVMe’den açılış için firmware’in NVMe önyüklemesini desteklemesi gerekir. UHCI üzerinde 64 baytlık toplu aktarım uçlarına sahip USB Mass Storage BOT aygıtları için 512 baytlık sektör okuma ve yazma eklendi. Başlangıçta takılı aygıtlar taranır. 4Kn, RAID/RST, UAS ve xHCI desteklenmez. Fiziksel donanım ve 32 bit UEFI doğrulanmadı.

## Lisans

Orux'un proje kodu GNU GPL v2 (`GPL-2.0-only`) lisanslıdır. Linux v6.12'den alınan [VirtIO RNG sürücüsü](https://github.com/torvalds/linux/blob/v6.12/drivers/char/hw_random/virtio-rng.c) kendi `GPL-2.0-or-later` bildirimini korur. [XZ Embedded](https://github.com/tukaani-project/xz-embedded/tree/52f2742ffcc8e19ad8fed94c03b8b16337b28bd0) kaynakları 0BSD lisanslıdır. Klavye tablolarının kaynağı olan XKB verisinin lisans bildirimleri ISO'daki `XKB-LICENSE.txt` dosyasında yer alır. Masaüstü duvar kâğıdı BasicOS için oluşturuldu.

Wine kökenli dize ve bellek işlevleri [Wine 10.0 NTDLL kaynak dosyasından](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/string.c) alınmıştır. Bu kopyaya Wine'ın LGPL 2.1 lisansının 3. bölümü uyarınca GPL v2 uygulanır ve geliştiricilerin telif bildirimleri kaynakta korunur. Tanınan API seti adları [Wine 10.0 API seti tablosuna](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/apisetschema/apisetschema.spec) dayanır.

SID ve ACL işlemlerinde [Wine 10.0 NTDLL güvenlik kaynak dosyası](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/sec.c) referans alınmış ve seçili işlemler GPL v2 altında uyarlanmıştır.

`CompareStringW` dil tabanlı sıralama, `CompareStringOrdinal` ise UTF-16 kod birimi karşılaştırması yapar. Varsayılan Windows dili için BasicOS dil ayarı kullanılır. Sıralama çağrıları 1 MiB ortak çalışma alanı kullanır. Kod Wine 10.0'dan LGPL 2.1'in 3. bölümü uyarınca GPL v2'ye uyarlanmıştır. [Wine kernelbase sıralama kodu](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/locale.c) · [Wine NTDLL karşılaştırma kodu](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/locale.c)

Windows uygulamaları seçilen dili `GetUserDefaultLocaleName` ve `GetSystemDefaultLocaleName` ile okuyabilir. Bölge seçiminde Winlator'ın İngilizce, Portekizce ve Rusça eşlemeleri kullanılır. `EnumSystemLocalesEx`, BasicOS'un 13 dilinin bölgesel ve nötr adlarını konuk uygulamanın geri çağrısına iletir. [Winlator LocaleHelper](https://github.com/brunodev85/winlator-app/blob/a030f552f452158a2db64fdb32b490fa19c0b48d/app/src/main/java/com/winlator/core/LocaleHelper.java)

`assets/wine-sort.nls.xz` dosyasını yeniden üretmek için Wine 10.0'daki `sortdefault.nls`, `locale.nls`, `l_intl.nls` ve `kernelbase.rgs` dosyalarını aynı dizine alın ve `python3 tools/wine-sort-data.py <dizin> assets/wine-sort.nls.xz` komutunu çalıştırın. [Wine NLS tabloları](https://github.com/wine-mirror/wine/tree/wine-10.0/nls) · [Wine dil sıralama kimlikleri](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/kernelbase.rgs)

Yerel Win32 adlandırılmış kanalları aynı konuk süreçte bayt veya mesaj aktarabilir. Olay nesneleriyle eşzamansız bağlantı ve okuma, bekleyen işlemi iptal etme ve mesajı tüketmeden inceleme desteklenir. Süreçler arası kanallar ve bekleyen eşzamansız yazma işlemleri ek çalışma gerektirir.

Kurulum aracındaki [exFAT büyük harf tablosu](https://github.com/exfatprogs/exfatprogs/blob/1.2.9/include/upcase_table.h), exfatprogs 1.2.9 kaynaklarından GPL-2.0-or-later bildirimi korunarak alınmıştır.


### Dosyalar ve Başlat

F3 ile Dosyalar açılır. Sol kenar çubuğundan uygulamalara, masaüstüne, indirilenlere, örneklere, çöp kutusuna ve sürücülere geçilir. Üst araç çubuğundan liste veya simge görünümünü seçebilir, arama yapabilir ve + ile klasör oluşturabilirsiniz. Diğer işlemler üç nokta menüsündedir.

- Liste görünümünde dosya simgesine, ızgara görünümünde dosya adına tıklamak öğeyi seçer. Uygulama klasöründeki EXE ve DEB dosyaları için **Başlat'a sabitle** veya P kullanılabilir. En fazla sekiz kısayol exFAT sistem diskine kaydedilir. Başlat'ta × ile kaldırabilirsiniz. Dosyayı taşıdıktan sonra yeniden sabitleyin.
- Diskler görünümü her aygıttaki ilk okunabilir NTFS veya exFAT bölümünü açar. Harici exFAT dosyaları salt okunur. NTFS 3.x için deneysel yazma mevcut dosyanın boyutunu korur. Arayüz en fazla 64 yazdırılabilir ASCII karakteri içeren tek satırlı bir dosyanın üzerine yazabilir. Yeni dosya oluşturma, günlük kurtarma, sıkıştırma, şifreleme ve seyrek alanlar desteklenmez. NTFS yazmayı yalnızca yedeklenmiş test imajlarında kullanın.
- JPEG, PNG, BMP ve MJPEG kodlu AVI görüntüleri çekirdekte çözülür. AVI ses oynatmaz. Boşluk oynatmayı duraklatır, geri silme tuşu klasöre döner.
- `tools/mines.c` küçük bir Win32 denemesidir. `make build/boot/mines.exe` gerçek PE32 dosyasını üretir. Tahtası sabittir. QEMU'da 11 ve 13 hamleleriyle güvenli kare ve mayın denenebilir.

Medya çözücüsünde stb_image, Ozone görüntü aktarımında zlib puff kullanılır. Lisanslar ilgili kaynak başlıklarındadır.

### Native I/O, bellek sıkıştırması ve Wayland önizlemesi

Bu değişiklikler Orux'un kendi freestanding çekirdeğindedir; Linux çekirdeği
veya Linux dağıtımı kullanılmaz. x86_64 ELF katmanında çalışma dizini ve
göreli yol işlemleri, `pipe`, yerel akış/dosya `readv/writev` ve konumlu
`preadv/pwritev` eklenmiştir (sınırlı soket ve memfd semantiği; tam POSIX
uyumluluğu değildir). `ramzip` gerçek seyrek ve sıkıştırılmış RAM blok
deposunu gösterir; `ramzip test` codec doğrulamasıdır. ELF uygulamaları
`/dev/zram0` üzerinde 1 MiB mantıksal alanı okuyup yazabilir; fiziksel veri
havuzu 256 KiB, sıkıştırılamaz veri havuzu doldurursa ENOSPC döner. Bu,
otomatik çekirdek sayfa takası değildir. `drivers ids` PCI donanım kimliğini
ve Windows INF eşleştirme kimliğini gösterir; Windows SYS/Linux KO dosyalarını
genel olarak yüklediğini iddia etmez.

Native Wayland önizlemesi `/tmp/orux-wayland-0` UNIX soketine bağlanır:
`wl_display`, `wl_registry`, `wl_compositor`, `wl_shm` ve sınırlı
xdg-shell v1, memfd/SCM_RIGHTS, XRGB/ARGB8888 SHM buffer ve commit ile
BasicOS'un mevcut framebuffer penceresine gerçek piksel aktarımı sağlar.
Dört bağlantı, sınırlı nesne sayısı, tek görüntü alanı vardır; giriş,
clipboard, layer-shell, DMA-BUF, çoklu pencere, tam xdg-shell ve güvenli
çok süreçli compositor henüz tamamlanmadı. Rust tabanlı mevcut LXQt panel
profilinin gerçek Qt/LXQt uygulamalarıyla çalışması ayrıca doğrulanmalıdır.
Tam Chromium/Electron, Mach-O ve yabancı kernel sürücüsü uyumluluğu
henüz doğrulanmış değildir.

`python3 tools/chrome-deps.py <orux-sysroot>` Chrome için verilen ABI
dosyalarını ve Debian 13 alternatif paket adlarını denetler. Eski curl
paketleri alternatif olarak ele alınır (sahte ABI sembolik bağlantısı yok).
Yerel paketlerin bulunması ancak ilk adımdır; sürüm ve dinamik bağlama
ayrıca doğrulanmalıdır.

Native görüntü denemesi: x86_64 kurulu test diskinde `run wayland-demo.elf` gerçek ELF, memfd ve SCM_RIGHTS üzerinden Wayland SHM piksel aktarımını dener. Başarılıysa dört renkli görüntü ve WAYLAND_DEMO_OK iletisi oluşur.
