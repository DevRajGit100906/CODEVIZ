// Hand-written fixture: two frames, a struct on the heap, and a crash.
// value_of is called twice; the first call returns, the second reads through
// a null pointer. call_crash.trace.jsonl next to this file is its trace.
#include <cstdio>
struct Node {
    int value;
    Node *next;
};
int value_of(Node *n) {
    return n->value;
};
int main() {
    Node *head = new Node{5, nullptr};
    int a = value_of(head);
    int b = value_of(head->next);
    printf("%d %d\n", a, b);
    return 0;
};