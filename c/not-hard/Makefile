# Makefile for the C++ chess bot (Disservin/chess-library, header-only)

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O3 -march=native -flto -Wall -Wextra -Wpedantic
LDFLAGS  ?= -flto

TARGET   := chess_bot
SRC      := main.cpp
OBJ      := $(SRC:.cpp=.o)
DEP      := $(OBJ:.o=.d)

# Если chess.hpp лежит в подпапке include/, добавьте путь:
# CPPFLAGS += -Iinclude
CPPFLAGS += -MMD -MP

.PHONY: all clean run debug release

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(CXXFLAGS) $(OBJ) -o $@ $(LDFLAGS)

%.o: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

# Отладочная сборка (без оптимизаций, с символами и ASan/UBSan)
debug: CXXFLAGS := -std=c++17 -O0 -g3 -Wall -Wextra -Wpedantic \
                   -fsanitize=address,undefined -fno-omit-frame-pointer
debug: LDFLAGS  := -fsanitize=address,undefined
debug: clean $(TARGET)

# Релизная сборка без -march=native (переносимая)
release: CXXFLAGS := -std=c++17 -O3 -Wall -Wextra -Wpedantic
release: LDFLAGS  :=
release: clean $(TARGET)

run: $(TARGET)
	@echo "Введите FEN (или пустую строку для стартовой позиции):"
	@./$(TARGET)

clean:
	rm -f $(OBJ) $(DEP) $(TARGET)

# Автозависимости от заголовков (включая chess.hpp)
-include $(DEP)
