# Makefile for the C++ chess bot (Disservin/chess-library, header-only)
# Локальная тестовая сборка: без LTO (он падает на некоторых тулчейнах)
# и с починенной целью release.

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
LDFLAGS  ?=
LTO      ?= 0

TARGET   := chess_bot
SRC      := main.cpp
OBJ      := $(SRC:.cpp=.o)
DEP      := $(OBJ:.o=.d)

CPPFLAGS += -MMD -MP -I../include

ifeq ($(LTO),1)
CXXFLAGS += -flto
LDFLAGS  += -flto
endif

.PHONY: all clean run debug static release

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(CXXFLAGS) $(OBJ) -o $@ $(LDFLAGS)

%.o: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

# Отладочная сборка с ASan/UBSan
debug: CXXFLAGS := -std=c++17 -O0 -g3 -Wall -Wextra -Wpedantic \
                   -fsanitize=address,undefined -fno-omit-frame-pointer
debug: LDFLAGS  := -fsanitize=address,undefined
debug: clean
	$(MAKE) all

# Статическая сборка: один файл, работает на любом Linux (не на Android)
static: clean
	$(MAKE) all CXXFLAGS="-std=c++17 -O2 -Wall -Wextra -Wpedantic" \
	             LDFLAGS="-static"

# Переносимая релизная сборка без -march=native
release: clean
	$(MAKE) all CXXFLAGS="-std=c++17 -O3 -Wall -Wextra -Wpedantic"

run: $(TARGET)
	@echo "Введите FEN (или пустую строку для стартовой позиции):"
	@./$(TARGET)

clean:
	rm -f $(OBJ) $(DEP) $(TARGET)

-include $(DEP)
