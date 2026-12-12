// A binary search tree: insert a handful of keys, then walk it in order.
// Exercises: heap objects with two pointers each, a tree of arrows,
// recursion over a structure rather than over numbers.
#include <cstdio>

struct Node {
    int key;
    Node *left;
    Node *right;
};

Node *make_node(int key) {
    Node *n = new Node;
    n->key = key;
    n->left = nullptr;
    n->right = nullptr;
    return n;
}

Node *insert(Node *root, int key) {
    if (root == nullptr)
        return make_node(key);
    if (key < root->key)
        root->left = insert(root->left, key);
    else if (key > root->key)
        root->right = insert(root->right, key);
    return root;
}

bool contains(const Node *root, int key) {
    if (root == nullptr)
        return false;
    if (key == root->key)
        return true;
    return key < root->key ? contains(root->left, key)
                           : contains(root->right, key);
}

void in_order(const Node *root, int out[], int &count) {
    if (root == nullptr)
        return;
    in_order(root->left, out, count);
    out[count++] = root->key;
    in_order(root->right, out, count);
}

void destroy(Node *root) {
    if (root == nullptr)
        return;
    destroy(root->left);
    destroy(root->right);
    delete root;
}

int main() {
    int keys[7] = {50, 30, 70, 20, 40, 60, 80};

    Node *root = nullptr;
    for (int i = 0; i < 7; ++i)
        root = insert(root, keys[i]);

    bool has40 = contains(root, 40);
    bool has45 = contains(root, 45);

    int sorted[7];
    int count = 0;
    in_order(root, sorted, count);

    printf("has40=%d has45=%d smallest=%d largest=%d\n",
           has40 ? 1 : 0, has45 ? 1 : 0, sorted[0], sorted[count - 1]);

    destroy(root);
    return 0;
}
