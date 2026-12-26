NebulaOS - الخطوة 4 : ring 3 حقيقي + multitasking
==================================================
(تتركّب بعد الخطوات 1 و 2 و 3. ما فماش تغيير في الـ Makefile.)

التركيب: انسخ الملفات في نفس المسارات (تعوّض القدام، الفروقات في diffs/):
   core/process.c   core/user_space.c   sys/syscall.c
   kernel/sched/context_switch.asm      include/user_proc.h  (جديد)

bug كبير لقيتو
--------------
context_switch.asm كان يعمل  "mov 12(%ebp), %esp"  يعني يحط في esp العنوان متاع
الـ field (&new->esp) بدل القيمة اللي فيه. أول context switch كان يقرا الـ "stack"
من داخل الـ PCB ويعمل ret لعنوان خايب. الـ kernel ما كانش يلاحظ لأنو ما فماش
process حقيقيين يتبدلو. صلّحتو (mov (%eax), %esp).

شنوا تبدّل
----------
* process_schedule : قبل كل switch يبدّل TSS.esp0 (stack الـ kernel متاع الـ process
  الجاي) و CR3 (address space متاعو). بدون هذا ring 3 ما يخدمش مع أكثر من process.
* process_bootstrap : كان process كان user يمشي لـ user_switch_to_user_mode (iret
  لـ ring 3) بدل ما يشغّل الكود في ring 0.
* process_exit / process_wait / process_terminate : يحرّرو الـ user address space
  (pages + page tables + directory). جربت: ما فماش leak.
* user_space.c :
    - user_process_create_image(image, size, entry_offset) : API جديدة.
      layout: code على 0x40000000 (read-only)، heap على 0x50000000، stack
      64KB تحت 0x80000000. user_process_create(filename, entry) القديمة تعمل
      wrapper (تنسخ 4KB من entry_point) باش ما يتكسرش اللي يستعملها.
    - fault من user (page fault، #GP، #UD...) يقتل الـ process برك مع exit code
      128+رقم الـ exception، ما يوقعش الـ kernel.
    - user_switch_to_user_mode يبني iret frame على kernel stack (القديم كان يبنيها
      على user stack)، CS/SS ثابتين (0x1B/0x23)، IF=1 و IOPL=0.
    - user_validate_pointer / copy_from_user / copy_to_user يفحصو page tables.
      القديم كان يقتل الـ process كان ebx/ecx/edx مش pointers صالحة، وهذا غلط
      لأنهم غالبا أرقام عادية.
    - user_allocate_heap يعمل map للصفحات فعلا (قبل كان يرجّع pointer غير mapped).
* syscall.c : sys_write يفحص pointer متاع الـ user (قبل، كان user يقدر يقرا ذاكرة
  الـ kernel بـ write(1, kernel_ptr, n))، يخرج على serial و VGA، وحد أقصى 4096
  byte لكل call. sys_wait و sys_pipe يفحصو pointers. execve/shm*/msg*/sem*
  يرجّعو -1 كان المنادي user، حتى نفحصو arguments متاعهم (خطوة 6).

الاختبارات (QEMU، مع process.c و user_space.c و syscall.c و context_switch.asm الحقيقيين)
----------------------------------------------------------------------------------
  30: process زوز في ring 3 مع preemption (A.B.B.A.A.B.)، exit codes صحيحة، ما فماش leak
  31: process يقرا ذاكرة kernel -> يتقتل بـ 142، والتاني يكمّل (7)، ما فماش leak
  32: process خبيث: write بـ kernel pointer / count كبير / execve -> مرفوضين، write عادي يخدم
  33: kernel process + 2 user processes مع بعضهم
  + إعادة الاختبارات القديمة (1، 2، 20، 21، 3، 8): كلهم يخدمو.

حاجات باقية (الخطوة 5 و 6)
---------------------------
* process_fork فاضل fake (ما ينسخش address space ولا يرجّع 0 للـ child). deep clone
  موجود في paging_clone_address_space، يلزم نربطوه بالـ trapframe.
* process_wait يرجّع exit code ما هوش pid، و sys_read يرجّع 0، ما فماش open/close.
* ما فماش locking: syscalls تخدم بـ interrupts مقفولة.
* ELF loader لـ user (execve) في الخطوة 6.
* ما جربتش البناء الكامل متاع مشروعك؛ كان make عطى error ابعثلي الـ output.
