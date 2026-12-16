FORMAT = clang-format-18
TIDY = clang-tidy-18 --config-file ./.clang-tidy -p build
PROJECT_FILES = $(shell find cyphal -iname *.h -o -iname *.cpp -o -iname *.c)
SHELL = bash

.ONESHELL:
.SHELLFLAGS += -e

.PHONY: help format lint validate arduino-lib arduino-pack arduino-check docs build

help:  ## Показать это сообщение
	@egrep -h '\s##\s' $(MAKEFILE_LIST) | awk 'BEGIN {FS = ":.*?## "}; {printf "\033[36m%-20s\033[0m %s\n", $$1, $$2}'

format:  ## Отформатировать код
	${FORMAT} -i $(PROJECT_FILES)

lint:  ## Запустить анализаторы и линтеры
	${TIDY} $(PROJECT_FILES)

validate: format lint

arduino-lib: arduino-pack  ## Совместимое имя для arduino-pack

arduino-pack:  ## Обновить Arduino-библиотеку в src
	python3 arduino_pack.py

arduino-check:  ## Проверить актуальность src без изменения файлов
	@tmp=$$(mktemp -d) && trap 'rm -rf "$$tmp"' EXIT && \
	    cp -R src cyphal libs arduino_pack.py arduino_build.json "$$tmp/" && \
	    python3 "$$tmp/arduino_pack.py" >/dev/null && \
	    diff -qr src "$$tmp/src" || { echo "Arduino check failed. Run make arduino-pack to refresh src."; exit 1; }

docs:  ## Собрать документацию
	$(MAKE) -C docs html

host-docs:  ## <dev only> Захостить документация на 8000 порту
	cd docs/_build/html
	python3 -m http.server 8000

build:  ## <dev only> Собрать библиотку локально с compile_commands.json
	cmake -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -S . -B build
	cmake  --build build
