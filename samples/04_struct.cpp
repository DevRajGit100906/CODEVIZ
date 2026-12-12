// A plain struct, passed by value and by reference, plus an array of them.
// Exercises: a named type with fields shown one per row, nested fields.
#include <cstdio>

struct Point {
    int x;
    int y;
};

struct Rect {
    Point topLeft;
    Point bottomRight;
};

int area_of(const Rect &r) {
    int width = r.bottomRight.x - r.topLeft.x;
    int height = r.bottomRight.y - r.topLeft.y;
    return width * height;
}

void move_by(Point &p, int dx, int dy) {
    p.x += dx;
    p.y += dy;
}

int main() {
    Point origin = {0, 0};
    move_by(origin, 3, 4);

    Rect box;
    box.topLeft = {1, 1};
    box.bottomRight = {5, 4};
    int area = area_of(box);

    Point corners[3] = {{0, 0}, {2, 7}, {9, 9}};
    int highest = corners[0].y;
    for (int i = 1; i < 3; ++i)
        if (corners[i].y > highest)
            highest = corners[i].y;

    printf("origin=(%d,%d) area=%d highest=%d\n", origin.x, origin.y, area, highest);
    return 0;
}
