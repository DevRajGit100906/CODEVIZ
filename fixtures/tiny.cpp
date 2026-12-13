// Hand-written fixture: the smallest program that still has one array and
// one heap pointer. The whole run is seven steps, so tiny.trace.jsonl next to
// this file can be read and checked by eye.
#include <cstdio>
int main() {
    int a[3] = {4, 8, 15};
    int *p = new int(a[2]);
    printf("total=%d\n", *p + a[0]);
    delete p;
    return 0;
};