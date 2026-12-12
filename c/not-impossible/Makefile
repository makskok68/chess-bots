# Makefile для Not Impossible (C++)
# Сборка: make
# Кладёт бинарник в bpy/bb/not-impossible.bb (сервер сам подхватит).

CXX      ?= clang++
CXXFLAGS ?= -std=c++17 -O3 -march=native -flto -Wall -Wextra -Wno-unused-parameter
LDFLAGS  ?= -flto
OUTDIR   ?= ./
TARGET   ?= $(OUTDIR)/not-impossible.bb

SRCS := main.cpp
OBJS := $(SRCS:.cpp=.o)

.PHONY: all clean rebuild

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(OUTDIR)
	$(CXX) $(OBJS) -o $(TARGET) $(LDFLAGS)
	@echo "[ok] $(TARGET)"

%.o: %.cpp chess.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

rebuild: clean all
