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

`build/BasicOS.iso` kurulum imajıdır. Kurulum ekranında arayüz dilini ve klavye düzenini ayrı ayrı seçin. Ağ adımında Ethernet DHCP veya çevrimdışı kurulum seçilebilir. Yerel kullanıcı adı, kullanıcı parolası ve ayrı sudo parolası isteğe bağlıdır. Ardından birincil IDE ana diskini inceleyin ve **Diske kur** düğmesiyle onaylayın. Kurulum diskinin başına 25 MiB'lik bir GRUB ve FAT16 imajı yazılır. Kurucu en az 25 MiB boyutunda, denetlediği ilk ve son sektörleri sıfırlanmış bir IDE disk kabul eder. Bu nedenle QEMU için yeni ve boş bir disk imajı kullanın.

Kurulum bitince ISO'yu çıkarın veya QEMU'yu kapatıp `make run-installed` komutunu çalıştırın. Dil ve klavye seçimi diskteki GRUB yapılandırmasında saklanır. Ağ ve hesap ayarları kurulu diskte ayrı bir yapılandırma kaydında tutulur. `make run32` 32 bit işlemciyle aynı kurucuyu açar. QEMU BIOS testleri 64 MiB, x86_64 UEFI testleri 256 MiB ayrılmış konuk RAM kullanır.

### Kendi program dosyalarını ekleme

QEMU kapalıyken kurulan diskin FAT16 bölümündeki `/apps` dizinine dosya kopyalayın. Aşağıdaki örnek, `make run` ile oluşturulan sanal disk içindir.

```sh
mcopy -i build/basicos-drive.img@@1048576 program.exe paket.deb ::/apps/
```

Diskten açtıktan sonra **Dosyalar** uygulamasında bir `.exe` veya `.deb` seçin. **Uyumluluk** penceresi yürütme çıktısını veya paket kurulumunun sonucunu gösterir. Dosyalar sonraki açılışlarda da diskte kalır. Bir `.deb` içindeki desteklenen komutlar kurulumdan sonra o oturumda çalışır. Dosyalar, kurulan FAT16 diskinin `/apps` alanında klasör açma ve oluşturma, ad değiştirme, dosya kopyalama ve yapıştırma, dosya veya boş klasör silme işlemlerini destekler. Dosya adına tıklamak varsayılan olarak dosyayı açar. **Ayarlar → Dosyalar** bölümünde **Tek tıklamayla aç** seçeneğini kapatırsanız, `.exe` ve `.deb` tıklamayla seçilir ve **Aç** düğmesiyle veya Enter ile açılır. Satırın solundaki kutu, dosyayı araç çubuğu işlemleri için seçer. Örnekler, sistemle gelen dosyaları açar. Disk ekranında ilk 64 öğe listelenir ve dosya açma boyutu 2 MiB ile sınırlıdır. Dosya işlemleri 63 UTF-8 baytına kadar uzun FAT adlarını destekler. Adlandırmada kullanılan Unicode karakterleri temel çok dilli düzlemle sınırlıdır.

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
| `apt update`, `apt list`, `apt install hello` | disk deposunu listele ve örnek paketi RAM'e kur |
| `dpkg -i hello.deb`, `hello` | Paketi dosyadan kur ve içindeki Linux ELF örneğini çalıştır |
| `run hello32.exe`, `run hello64.exe` | Örnek Windows PE32 ve PE32+ konsol programlarını çalıştır |
| `ping <hedef>`, `ip`, `drivers` | Hazır gelen ağ ve donanım komutları |
| `sudo <komut>`, `lock` | Korumalı komutu çalıştır veya ekranı kilitle |
| `cpp-demo` | Birlikte gelen freestanding C++ konsol programını çalıştır |
| `rng` | VirtIO RNG aygıtından 16 rastgele bayt oku |
| `web file:basicos.html`, `web http://10.0.2.2:8000/` | Yerel belge veya HTTP sayfası aç. İkinci adres için QEMU ana makinesinde 8000 portunda HTTP sunucusu gerekir. |

Üst çubukta BasicOS simgesi, etkin uygulamanın menüsü, Görünüm, Pencere, Yardım ve Ağ bulunur. Üst çubuktaki veya Dosyalar’daki Ağ düğmesi doğrudan **Ayarlar → Ağ** bölümüne gider. Buradan IPv4 adresini ve ağ aygıtlarını görebilir, DHCP’yi sınayabilirsiniz. Etkin uygulamanın menüsü, yüzen Dock ve alt soldaki Başlat menüsü beş yerleşik uygulamayı açar. Başlat menüsünde ad yazarak uygulama arayabilirsiniz. Pencerenin sağ üstündeki düğmeler pencereyi küçültür, genişletir veya kapatır. Basic Web'in adresini Tab ile ya da kutuya tıklayarak temizleyin ve Enter veya Git ile açın. Oklar veya Page Up/Page Down sayfayı kaydırır. GRUB seri konsolu ve terminal COM1 üzerinden kullanılabilir. Masaüstü PS/2 ve desteklenen USB HID klavye ve fare girişini destekler.

Ayarlar'da pencere temasını, duvar kâğıdını, masaüstü widget'larını ve saat biçimini değiştirebilirsiniz. Hakkında bölümünde işlemci modeli, mimari, RAM, IDE disk kapasitesi, açılış türü ve ekran sürücüsü gösterilir. Donanım bölümü ağ ve aygıt durumlarını listeler. Tab ve ok tuşları odak değiştirir, Enter veya Boşluk seçimi uygular. Değişiklikler anında uygulanır ve oturum boyunca tutulur.

### Hesap ve kilit ekranı

**Ayarlar → Hesap** bölümünden yerel kullanıcı adını ve parolaları güncelleyebilirsiniz. Kullanıcı parolası seçildiyse diskten açılış kilit ekranıyla başlar. Başlat menüsünden veya `lock` komutuyla ekranı yeniden kilitleyebilirsiniz. Sudo parolası paket kurulumlarını ve terminalden yeniden başlatmayı korur. Ayrı bir sudo parolası yoksa bu işler için kullanıcı parolası kullanılır. Parolalar diskte tuzlu PBKDF2-HMAC-SHA256 özetleri olarak saklanır. Bunlar BasicOS arayüzünün ve yerleşik komutların parola denetimleridir. Sistem tek yerel hesapla çalışır ve Unix süreç yetkilendirmesi veya disk şifrelemesi içermez.

## Dil ve klavye

Kurulum ve ana arayüz 13 dil içerir. Türkçe, İngilizce, Almanca, İspanyolca, Fransızca, İtalyanca, Portekizce, Hollandaca, Lehçe, Romence, Rusça, Ukraynaca ve Yunanca seçilebilir. Çevirisi bulunmayan metinler İngilizce gösterilir. Kurulumda 24 klavye düzeni vardır. Tuş tabloları derleme sırasında sistemin XKB verisinden üretilir. Shift ve AltGr desteklenir. Birleşik tuş dizileri yerine ölü tuşlar tek başına aksan karakterini girer.

## Uyumluluk kapsamı

- **Linux sürücüsü.** Linux v6.12'nin VirtIO RNG sürücüsü aynen derlenir. Orux, bu sürücünün ihtiyaç duyduğu küçük bir Linux API katmanını ve eski VirtIO PCI taşımasını sağlar. Genel Linux `.ko` modül yükleme desteği bu sürümün dışında.
- **Linux komutları ve paketleri.** Paket aracı yerel bir Orux uygulamasıdır. `data.tar` ve `data.tar.xz` içindeki normal `usr/bin` dosyalarını RAM'de erişilebilir kılar. Debian ağ depoları, bağımlılık çözümleme ve kurulum betikleri bu sürümün dışında. ELF yorumlayıcısı küçük statik x86/x86_64 örnekleri için Linux `write` ve `exit` çağrılarını uygular.
- **Windows programları.** Yorumlayıcı sınırlı bir x86 komut kümesiyle `msvcrt.dll` ve `ucrtbase.dll` içindeki `puts`, `strlen`, `memcpy` ve `memset` çağrılarını, ayrıca bazı `kernel32.dll` çağrılarını tanır. Standart çıktı Uyumluluk penceresinde gösterilir. Tam .NET Framework, Visual C++ Redistributable ve genel grafik arayüzlü Windows uygulamaları bu sürümün dışında.
- **Ağ.** Realtek RTL8139 ve Intel 82540EM sürücüleri IPv4, DHCP, ARP, DNS, ICMP yankısı ve basit TCP sağlar. DHCP başarısız olursa QEMU kullanıcı ağı için varsayılan adresler kullanılır.
- **USB, ekran, Wi-Fi ve Bluetooth.** USB UHCI kök bağlantı noktalarında HID klavye ve fare çalışır. QEMU BGA ekran modu doğrudan ayarlanır, diğer durumlarda GRUB görüntü belleği kullanılır. Kablosuz PCI ağ denetleyicileri ve Bluetooth denetleyicileri için algılama eklenmiştir. USB Bluetooth için HCI sürüm sorgusu vardır. Wi-Fi bağlantısı, Bluetooth eşleştirme, USB depolama, xHCI ve GPU hızlandırma bu sürümün dışında.
- **Basic Web.** IPv4, HTTP/1.0 ve metin olarak temel HTML görüntüleme içerir. HTTPS, JavaScript ve CSS işleme bu sürümün dışında.
- **Depolama.** Kurucu ve uygulama okuma desteği birincil ATA/IDE ana disk ile FAT16 düzenini kullanır. NVMe, AHCI ve USB depolama sürücüleri bu sürümün dışında. Fiziksel donanım ve 32 bit UEFI doğrulanmadı.

## Lisans

Orux'un proje kodu GNU GPL v2 (`GPL-2.0-only`) lisanslıdır. Linux v6.12'den alınan [VirtIO RNG sürücüsü](https://github.com/torvalds/linux/blob/v6.12/drivers/char/hw_random/virtio-rng.c) kendi `GPL-2.0-or-later` bildirimini korur. [XZ Embedded](https://github.com/tukaani-project/xz-embedded/tree/52f2742ffcc8e19ad8fed94c03b8b16337b28bd0) kaynakları 0BSD lisanslıdır. Klavye tablolarının kaynağı olan XKB verisinin lisans bildirimleri ISO'daki `XKB-LICENSE.txt` dosyasında yer alır. Masaüstü duvar kâğıdı BasicOS için oluşturuldu.
