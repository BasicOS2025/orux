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

`build/BasicOS.iso` kurulum imajıdır. Kurulum ekranında arayüz dilini ve klavye düzenini ayrı ayrı seçin. Ardından birincil IDE ana diskini inceleyin ve **Diske kur** düğmesiyle onaylayın. Kurulum diskinin başına 25 MiB'lik bir GRUB ve FAT16 imajı yazılır. Kurucu en az 25 MiB boyutunda, denetlediği ilk ve son sektörleri sıfırlanmış bir IDE disk kabul eder. Bu nedenle QEMU için yeni ve boş bir disk imajı kullanın.

Kurulum bitince ISO'yu çıkarın veya QEMU'yu kapatıp `make run-installed` komutunu çalıştırın. Dil ve klavye seçimi diskteki GRUB yapılandırmasında saklanır. `make run32` 32 bit işlemciyle aynı kurucuyu açar. QEMU BIOS testleri 64 MiB, x86_64 UEFI testleri 256 MiB ayrılmış konuk RAM kullanır.

### Kendi program dosyalarını ekleme

QEMU kapalıyken kurulan diskin FAT16 bölümündeki `/apps` dizinine dosya kopyalayın. Aşağıdaki örnek, `make run` ile oluşturulan sanal disk içindir.

```sh
mcopy -i build/basicos-drive.img@@1048576 program.exe paket.deb ::/apps/
```

Diskten açtıktan sonra **Dosyalar** uygulamasında bir `.exe` veya `.deb` seçin. **Uyumluluk** penceresi yürütme çıktısını veya paket kurulumunun sonucunu gösterir. Dosyalar sonraki açılışlarda da diskte kalır. Bir `.deb` içindeki desteklenen komutlar kurulumdan sonra o oturumda çalışır. Dosyalar, kurulan FAT16 diskinin `/apps` alanında klasör açma ve oluşturma, ad değiştirme, dosya kopyalama ve yapıştırma, dosya veya boş klasör silme işlemlerini destekler. Bir dosya adına tıklamak dosyayı açar. Satırın solundaki kutu, dosyayı araç çubuğu işlemleri için seçer. Örnekler, sistemle gelen dosyaları açar. Disk ekranında ilk 64 öğe listelenir ve dosya açma boyutu 2 MiB ile sınırlıdır. Dosya işlemleri 63 UTF-8 baytına kadar uzun FAT adlarını destekler. Adlandırmada kullanılan Unicode karakterleri temel çok dilli düzlemle sınırlıdır.

## Masaüstü ve komutlar

| Kısayol veya komut | İşlev |
| --- | --- |
| F1 / F2 / F3 / F4 / F5 | Terminal, Basic Web, Dosyalar, Ayarlar, Uyumluluk |
| Esc | Açık menüyü veya iletişim kutusunu kapat, ardından masaüstüne dön |
| F10, oklar, Enter | Üst menüyü aç, gezin ve seç |
| `help`, `uname`, `free`, `ls`, `pwd`, `echo`, `cat` | Yerleşik terminal komutları |
| `apt update`, `apt list`, `apt install hello` | disk deposunu listele ve örnek paketi RAM'e kur |
| `dpkg -i hello.deb`, `hello` | Paketi dosyadan kur ve içindeki Linux ELF örneğini çalıştır |
| `run hello32.exe`, `run hello64.exe` | Örnek Windows PE32 ve PE32+ konsol programlarını çalıştır |
| `rng` | VirtIO RNG aygıtından 16 rastgele bayt oku |
| `web file:basicos.html`, `web http://10.0.2.2:8000/` | Yerel belge veya HTTP sayfası aç. İkinci adres için QEMU ana makinesinde 8000 portunda HTTP sunucusu gerekir. |

Üst çubukta BasicOS simgesi, etkin uygulamanın menüsü, Görünüm, Pencere ve Yardım bulunur. Etkin uygulamanın menüsü ve yüzen Dock, beş yerleşik uygulamayı açar. Pencerenin sağ üstündeki düğmeler pencereyi küçültür, genişletir veya kapatır. Basic Web'in adresini Tab ile ya da kutuya tıklayarak temizleyin ve Enter veya Git ile açın. Oklar veya Page Up/Page Down sayfayı kaydırır. GRUB seri konsolu ve terminal COM1 üzerinden kullanılabilir. Masaüstü fare ve standart QWERTY PS/2 klavye girişini destekler.

Ayarlar'da pencere temasını, duvar kâğıdını, masaüstü widget'larını ve saat biçimini değiştirebilirsiniz. Sistem bilgileri Hakkında bölümünde. Tab ve ok tuşları odak değiştirir, Enter veya Boşluk seçimi uygular. Değişiklikler anında uygulanır ve oturum boyunca tutulur.

## Dil ve klavye

Kurulum ve ana arayüz 13 dil içerir. Türkçe, İngilizce, Almanca, İspanyolca, Fransızca, İtalyanca, Portekizce, Hollandaca, Lehçe, Romence, Rusça, Ukraynaca ve Yunanca seçilebilir. Çevirisi bulunmayan metinler İngilizce gösterilir. Kurulumda 24 klavye düzeni vardır. Tuş tabloları derleme sırasında sistemin XKB verisinden üretilir. Shift ve AltGr desteklenir. Birleşik tuş dizileri yerine ölü tuşlar tek başına aksan karakterini girer.

## Uyumluluk kapsamı

- **Linux sürücüsü.** Linux v6.12'nin VirtIO RNG sürücüsü aynen derlenir. Orux, bu sürücünün ihtiyaç duyduğu küçük bir Linux API katmanını ve eski VirtIO PCI taşımasını sağlar. Genel Linux `.ko` modül yükleme desteği bu sürümün dışında.
- **Linux komutları ve paketleri.** Paket aracı yerel bir Orux uygulamasıdır. `data.tar` ve `data.tar.xz` içindeki normal `usr/bin` dosyalarını RAM'de erişilebilir kılar. Debian ağ depoları, bağımlılık çözümleme ve kurulum betikleri bu sürümün dışında. ELF yorumlayıcısı küçük statik x86/x86_64 örnekleri için Linux `write` ve `exit` çağrılarını uygular.
- **Windows programları.** Yorumlayıcı sınırlı bir x86 komut kümesiyle `msvcrt.dll!puts` ile `kernel32.dll` içindeki `ExitProcess`, `GetStdHandle`, `WriteFile` ve `GetLastError` çağrılarını tanır. `WriteFile` çıktısı konsola yönlendirilir. Genel Win32 uygulamaları ve grafik arayüzlü Windows programları bu sürümün dışında.
- **Basic Web.** QEMU kullanıcı ağında RTL8139 ile IPv4, DNS, HTTP/1.0 ve metin olarak temel HTML görüntüleme içerir. HTTPS, JavaScript ve CSS işleme bu sürümün dışında.
- **Depolama.** Kurucu ve uygulama okuma desteği birincil ATA/IDE ana disk ile FAT16 düzenini kullanır. NVMe, AHCI ve USB depolama sürücüleri bu sürümün dışında. Fiziksel donanım ve 32 bit UEFI doğrulanmadı.

## Lisans

Orux'un proje kodu GNU GPL v2 (`GPL-2.0-only`) lisanslıdır. Linux v6.12'den alınan [VirtIO RNG sürücüsü](https://github.com/torvalds/linux/blob/v6.12/drivers/char/hw_random/virtio-rng.c) kendi `GPL-2.0-or-later` bildirimini korur. [XZ Embedded](https://github.com/tukaani-project/xz-embedded/tree/52f2742ffcc8e19ad8fed94c03b8b16337b28bd0) kaynakları 0BSD lisanslıdır. Klavye tablolarının kaynağı olan XKB verisinin lisans bildirimleri ISO'daki `XKB-LICENSE.txt` dosyasında yer alır. Masaüstü duvar kâğıdı BasicOS için oluşturuldu.
