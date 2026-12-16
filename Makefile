ifeq ($(shell uname -s),Darwin)
LLVM := $(shell brew --prefix llvm@18)
FORMAT ?= $(LLVM)/bin/clang-format
TIDY ?= $(LLVM)/bin/clang-tidy
# Match clang-tidy to its own libc++ and use the active macOS SDK for C headers.
TIDY_FLAGS += --extra-arg=-nostdinc++ --extra-arg=-isystem$(LLVM)/include/c++/v1
export SDKROOT ?= $(shell xcrun --show-sdk-path)
endif

FORMAT ?= clang-format-18
TIDY ?= clang-tidy-18
DSDL_DIR ?= $(if $(wildcard ../types/public_regulated_data_types),../types,../cyphal_types)
SOURCES := $(shell find cyphal -type f \( -name '*.cpp' -o -name '*.c' \) | sort)
HEADERS := $(shell find cyphal -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.tpp' \) | sort)
PROJECT_FILES := $(SOURCES) $(HEADERS)
TIDY_FLAGS += --config-file=.clang-tidy --warnings-as-errors='*' --header-filter='(^|/)cyphal/'
SHELL = bash

.ONESHELL:
.SHELLFLAGS += -e

.PHONY: help format format-check lint validate test test-build arduino-lib arduino-pack arduino-check docs build

help:  ## Показать это сообщение
	@egrep -h '\s##\s' $(MAKEFILE_LIST) | awk 'BEGIN {FS = ":.*?## "}; {printf "\033[36m%-20s\033[0m %s\n", $$1, $$2}'

format:  ## Отформатировать код
	${FORMAT} -i $(PROJECT_FILES)

format-check:  ## Проверить форматирование без изменения файлов
	$(FORMAT) --dry-run --Werror $(PROJECT_FILES)

# Include templates after their declarations. Use the same DSDL as the tests.
lint: test-build  ## Проверить исходники и заголовки с clang-tidy
	printf '#include "%s"\n' cyphal/cyphal.h $(filter-out cyphal/cyphal.h,$(HEADERS)) > build/async/headers.cpp
	$(TIDY) $(TIDY_FLAGS) -p build/async $(SOURCES)
	for standard in c++17 c++20; do \
	    $(TIDY) $(TIDY_FLAGS) build/async/headers.cpp -- -std=$$standard \
	        -I. -Ilibs -Ibuild/async/cyphal_types/traits -Ibuild/async/cyphal_types/c || exit 1; \
	done

validate: format-check lint arduino-check  ## Проверить стиль, код и Arduino-пакет

test-build:
	cmake -S tests/async -B build/async -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DDSDL_DIR="$(abspath $(DSDL_DIR))"
	cmake --build build/async

test: test-build  ## Запустить тесты C++17 и C++20
	ctest --test-dir build/async --output-on-failure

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

build:  ## Собрать библиотеку с compile_commands.json
	cmake -S . -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
	cmake --build build
