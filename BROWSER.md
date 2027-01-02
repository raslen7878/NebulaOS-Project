# متصفح NebulaOS: كيفاش يخدم

متصفح صغير مكتوب داخل نظام NebulaOS، يخدم بالأمر `web`.

## الرحلة متاع صفحة

```
web https://example.com
  │
  ├─ 1. DNS      الاسم → IP
  ├─ 2. TCP      فتح الاتصال
  ├─ 3. TLS      تشفير وتثبيت من الشهادة (HTTPS برك)
  ├─ 4. HTTP     طلب الصفحة (و redirect كان لزم)
  ├─ 5. JS       Duktape يشغل السكريبتات
  └─ 6. الرسم    HTML + CSS → الشاشة
```

## وين الكود

| الملف | شنو فيه |
|---|---|
| `drivers/network.c` | ARP, IP, DHCP, DNS, TCP |
| `apps/web/tls.c` | HTTPS بـ BearSSL |
| `core/shell.c` | الأمر `web` وجلب الصفحات |
| `apps/web/web.c` | الرسم، CSS، الـ keyboard |
| `apps/web/js.c` | Duktape، DOM مبسط، جدول العناصر |

## الفكرة الأساسية

ما فماش شجرة DOM كاملة. الصفحة تقعد **نص**، والرسم يقراه من فوق لتحت ويرسم طول. كي JavaScript يبدل حاجة، يتبدل النص ونعاودو نرسمو. وجدول العناصر يتعمر كان كي نحتاجو `parentElement`.

## التشغيل

```bash
sh scripts/get_bearssl.sh      # مرة وحدة
make && make iso
qemu-system-i386 -cpu max -cdrom nebula.iso -boot d -m 512M -vga std \
  -drive file=hd.img,format=raw,if=ide -serial file:serial.log \
  -netdev user,id=n0 -device rtl8139,netdev=n0
```

في NebulaOS: `web` ولا `web frogfind.com`.
المفاتيح: `j`/`k` للـ scroll، الأرقام للروابط والأزرار، `q` تخرج.

أخطاء JavaScript تلقاها في `serial.log`.

## كيفاش تعاون

أسهل بداية: زيد tag جديد في دالة `render` في `apps/web/web.c`.

```c
else if (is_tag(p, "aside") || is_tag(p, "/aside")) newline(8);
```

أفكار أكبر:

- الحروف العربية (خط، تشكيل، من اليمين لليسار)
- `createElement` و `appendChild`
- الكليك بالفأرة
- زر الرجوع

## ملاحظة على الأمان

المتصفح و JavaScript يخدمو في الـ kernel (ring 0). يعني bug تنجم توقف ولا تتحكم في النظام كامل. جربو في QEMU، وما تدخلش كلمات سر حقيقية.
