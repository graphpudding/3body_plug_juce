// Пиним новые glibc-2.43 символы к их давним версиям, чтобы плагин грузился
// на хостах со старым glibc (например, Flatpak-рантайм Bitwig =
// org.freedesktop.Platform 25.08 → glibc 2.42). Сборка на хосте с glibc 2.43
// иначе затягивает atan2f@GLIBC_2.43 / sqrtf@GLIBC_2.43, которых там нет.
// Старые версии @GLIBC_2.2.5 существуют и семантически идентичны.
// Force-include во все TU через add_compile_options(-include ...).
#if defined(__linux__) && defined(__x86_64__)
__asm__(".symver atan2f, atan2f@GLIBC_2.2.5");
__asm__(".symver sqrtf,  sqrtf@GLIBC_2.2.5");
#endif
