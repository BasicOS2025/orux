# Orux / OrxanOS

Orux, OrxanOS için C ve x86 assembly ile sıfırdan yazılmış bağımsız çekirdektir. GNU GRUB, Multiboot2 üzerinden 32 bit x86 veya 64 bit x86_64 çekirdeğini başlatır. İki çekirdek aynı canlı ISO'da bulunur. 32 bit işlemcide GRUB otomatik olarak 32 bit seçeneğini seçer.

## Derleme ve çalıştırma

Debian tabanlı bir derleme makinesinde gereken araçlar:

```sh
sudo apt-get install build-essential binutils python3-pil fonts-dejavu-core \
  grub-common grub-pc-bin grub-efi-amd64-bin grub-efi-ia32-bin xorriso mtools qemu-system-x86
make -j"$(nproc)"
make verify
make run
```

`build/OrxanOS.iso` canlı imajdır. `make run32` 32 bit işlemciyle QEMU'yu başlatır. BIOS için komutlar 64 MiB konuk RAM ayırır. QEMU OVMF ile UEFI denemesi için 256 MiB konuk RAM kullanıldı. Terminaldeki `free` komutu, ürün yazılımının bildirdiği kullanılabilir belleği ve çekirdek imajı ile açılış modüllerinin yaklaşık boyutunu gösterir. Çekirdek ve modüller yaklaşık 8 MiB tutar. Bu değer QEMU'nun ana makinedeki bellek tüketimini kapsamaz.

## Masaüstü ve komutlar

| Kısayol veya komut | İşlev |
| --- | --- |
| F1 / F2 / F3 / F4 | Terminal, Orxan Web, Dosyalar, Ayarlar |
| Esc | Masaüstüne dön |
| `help`, `uname`, `free`, `ls`, `pwd`, `echo`, `cat` | Yerleşik terminal komutları |
| `apt update`, `apt list`, `apt install hello` | CD deposunu listele ve örnek paketi RAM'e kur |
| `dpkg -i hello.deb`, `hello` | Paketi dosyadan kur ve içindeki Linux ELF örneğini çalıştır |
| `run hello32.exe`, `run hello64.exe` | Örnek Windows PE32 ve PE32+ konsol programlarını çalıştır |
| `rng` | VirtIO RNG aygıtından 16 rastgele bayt oku |
| `web file:orxan.html`, `web http://10.0.2.2:8000/` | Yerel belge veya HTTP sayfası aç. İkinci adres için QEMU ana makinesinde 8000 portunda HTTP sunucusu gerekir. |

Üst çubuktaki Uygulamalar menüsü ve yüzen Dock, dört yerleşik uygulamayı açar. Pencerenin sağ üstündeki düğmeler pencereyi küçültür, genişletir veya kapatır. Orxan Web'in adresini Tab ile ya da kutuya tıklayarak temizleyin ve Enter veya Git ile açın. Oklar veya Page Up/Page Down sayfayı kaydırır. GRUB seri konsolu ve terminal COM1 üzerinden kullanılabilir. Masaüstü fare ve standart QWERTY PS/2 klavye girişini destekler.

Ayarlar'da pencere temasını, duvar kâğıdını, masaüstü widget'larını ve saat biçimini değiştirebilirsiniz. Sistem bilgileri Hakkında bölümünde. Tab ve ok tuşları odak değiştirir, Enter veya Boşluk seçimi uygular. Değişiklikler anında uygulanır ve oturum boyunca tutulur.

## Uyumluluk kapsamı

- **Linux sürücüsü.** Linux v6.12'nin VirtIO RNG sürücüsü aynen derlenir. Orux, bu sürücünün ihtiyaç duyduğu küçük bir Linux API katmanını ve eski VirtIO PCI taşımasını sağlar. Genel Linux `.ko` modül yükleme desteği bu sürümün dışında.
- **Linux komutları ve paketleri.** Paket aracı yerel bir Orux uygulamasıdır. `data.tar` ve `data.tar.xz` içindeki normal `usr/bin` dosyalarını RAM'de erişilebilir kılar. Debian ağ depoları, bağımlılık çözümleme ve kurulum betikleri bu sürümün dışında. ELF yorumlayıcısı küçük statik x86/x86_64 örnekleri için Linux `write` ve `exit` çağrılarını uygular.
- **Windows programları.** Yorumlayıcı sınırlı bir x86 komut kümesiyle `msvcrt.dll!puts` ve `kernel32.dll!ExitProcess` çağrılarını tanır. Genel Win32 uygulamaları ve grafik arayüzlü Windows programları bu sürümün dışında.
- **Orxan Web.** QEMU kullanıcı ağında RTL8139 ile IPv4, DNS, HTTP/1.0 ve metin olarak temel HTML görüntüleme içerir. HTTPS, JavaScript ve CSS işleme bu sürümün dışında.
- **Oturum.** Dosyalar ve programlar ISO'dan Multiboot2 modülleriyle yüklenir. Ek bir dosyayı denemek için imaj ağacına kopyalayıp ilgili GRUB menü girdisine `module2 /boot/dosya dosya` ekleyin. Paket kurulumları yeniden başlatmada silinir. Fiziksel donanım ve 32 bit UEFI bu sürümde doğrulanmadı.

## Lisans

Orux'un proje kodu GNU GPL v2 (`GPL-2.0-only`) lisanslıdır. Linux v6.12'den alınan [VirtIO RNG sürücüsü](https://github.com/torvalds/linux/blob/v6.12/drivers/char/hw_random/virtio-rng.c) kendi `GPL-2.0-or-later` bildirimini korur. [XZ Embedded](https://github.com/tukaani-project/xz-embedded/tree/52f2742ffcc8e19ad8fed94c03b8b16337b28bd0) kaynakları 0BSD lisanslıdır. Masaüstü duvar kâğıdı OrxanOS için oluşturuldu.
