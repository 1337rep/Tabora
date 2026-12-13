# Как обновить выпуск Tabora на GitHub

1. Соберите пакеты командой `packaging/build.ps1` с доступным Inno Setup и CMake.
2. Проверьте установщик, архив и контрольные суммы в папке `dist`.
3. В публичном репозитории откройте **Releases → Draft a new release**. Выберите тег новой версии на коммите с соответствующим кодом.
4. Добавьте описание и прикрепите установщик, Portable ZIP и SHA256SUMS.txt.
5. Сохраните черновик, проверьте вложения и опубликуйте выпуск.

Справка GitHub [Managing releases in a repository](https://docs.github.com/en/repositories/releasing-projects-on-github/managing-releases-in-a-repository).
