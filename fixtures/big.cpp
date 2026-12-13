#include <iostream>
#include <vector>
#include <tuple>
#include <deque>
#include <functional>
#include <stack>
#include <chrono>
#include <cstdint>
#include <algorithm>
#include <map>
#include <set>
#include <queue>
#include <sstream>
#include <random>
#include <array>

using namespace std;
using ll = long long;
using pi = pair<int, int>;
using pll = pair<ll, ll>;
using vi = vector<int>;
using vll = vector<ll>;
using vpi = vector<pi>;
using vpll = vector<pll>;

#define F(i, a, b) for (int i = a; i < (b); ++i)
#define F_R(i, a, b) for (int i = (a); i >= (b); --i)
#define all(x) begin(x), end(x)
#define sz(x) (int)(x).size()
#define x first
#define y second
 
const int MOD = 1e9+7;
const ll INF = 1e18;

//Two pointers, prefix sums, monotonic stacks
template <typename T, typename Cmp>
vector<T> slidingWindowCmp(vector<T>& nums, int k, Cmp cmp) {
    int n = nums.size();
    if (n == 0 || k > n) return {};
    deque<int> mx;
    vector<T> ans;
    for (int i = 0; i < n; i++) {
        while (!mx.empty() && mx.front() <= i-k) {
            mx.pop_front();
        };
        while (!mx.empty() && cmp(nums[mx.back()], nums[i])) {
            mx.pop_back();
        };
        mx.push_back(i);
        if (i >= k-1) {
            ans.push_back(nums[mx.front()]);
        };
    };
    return ans;
};
template<typename T>
vector<T> mxSlidingWindow(vector<T>& nums, int k) {
    return slidingWindowCmp(nums, k, less<T>());
};
template<typename T>
vector<T> mnSlidingWindow(vector<T>& nums, int k) {
    return slidingWindowCmp(nums, k, greater<T>());
};
template<typename T>
vector<T> rangedUpdt(vector<T>& nums, vector<tuple<int, int, T>>& updates) {
    int n = nums.size();
    vector<T> diff(n+1, 0);
    for(auto& [l, r, val] : updates) {
        diff[l] += val;
        diff[r+1] -= val;
    };
    vector<T> res(n);
    T run = 0;
    for(int i = 0; i < n; i++) {
        run += diff[i];
        res[i] = nums[i]+run;
    };
    return res;
};
template <typename T, typename Cmp>
vector<int> nearestOptElem(vector<T>&nums, Cmp cmp) {
    int n = nums.size();
    stack<int> st;
    vector<int> res(n, -1);
    for (int i = 0; i < n; i++) {
        while (!st.empty() && cmp(nums[st.top()], nums[i])) {
            res[st.top()] = i;
            st.pop();
        };
        st.push(i);
    };
    return res;
};
template <typename T>
vector<int> nearestSmall(vector<T>& nums) {
    return nearestOptElem(nums, greater<T>());
};
template <typename T>
vector<int> nearestLarge(vector<T>& nums) {
    return nearestOptElem(nums, less<T>());
};
struct custom_hash {
    static uint64_t splitmix64(uint64_t x) {
        x += 0x9e3779b97f4a7c15;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9;
        x = (x ^ (x >> 27)) * 0x94d049bb133111eb;
        return x ^ (x >> 31);
    };
    size_t operator()(uint64_t x) const {
        static const uint64_t FIXED_RANDOM =
            chrono::steady_clock::now().time_since_epoch().count();
        return splitmix64(x + FIXED_RANDOM);
    };
};
//Binary search on the answer
//ll i = firstTrue(0, sz(a)-1, [&](ll j){ return a[j] >= 3; }); an example for F
template <typename F>
ll firstTrue(ll lo, ll hi, F pred) {
    hi++;
    while (lo < hi) {
        ll mid = lo + (hi-lo)/2;
        if (pred(mid)) hi = mid;
        else lo = mid+1;
    };
    return lo;
};
template <typename F>
ll lastTrue(ll lo, ll hi, F pred) {
    lo--;
    while (lo < hi) {
        ll mid = lo+(hi-lo+1)/2;
        if (pred(mid)) lo = mid;
        else hi = mid-1;
    };
    return lo;
};
template <typename F>
double firstTrueReal (double lo, double hi, F pred) {
    for(int it = 0; it < 100; it++) {
        double mid = (lo+hi)/2;
        if (pred(mid)) hi = mid;
        else lo = mid;
    };
    return lo;
};
//Greedy and exchange arguments
template<typename T>
using min_heap = priority_queue<T, vector<T>, greater<T>>;
template<typename T>
using max_heap = priority_queue<T, vector<T>, less<T>>;
/*
By default, the largest element is at the top. This is the max heap, and uses less function.
Greater<T> -> it checks a>b, and priority queue has the smallest element at the top. 
Less<T> checks the opposite, and returns the opposite order.
*/
struct ArgMinSegTree {
    int n;
    vector<int> t;              // t[node] = INDEX of the minimum in that node's range
    const vector<int>* src;
    ArgMinSegTree(const vector<int>& arr) : n(arr.size()), t(4*arr.size()), src(&arr) {
        if (n) build(1, 0, n-1);
    }
    int better(int i, int j) const { return (*src)[i] < (*src)[j] ? i : j; }
    void build(int node, int nl, int nr) {
        if (nl == nr) { t[node] = nl; return; }
        int mid = (nl+nr)/2;
        build(2*node, nl, mid);
        build(2*node+1, mid+1, nr);
        t[node] = better(t[2*node], t[2*node+1]);
    }
    int qry(int node, int nl, int nr, int l, int r) const {
        if (l <= nl && nr <= r) return t[node];
        int mid = (nl+nr)/2;
        if (r <= mid) return qry(2*node,   nl,    mid, l, r);
        if (l >  mid) return qry(2*node+1, mid+1, nr,  l, r);
        return better(qry(2*node, nl, mid, l, r), qry(2*node+1, mid+1, nr, l, r));
    }
    int argmin(int l, int r) const { return qry(1, 0, n-1, l, r); }  // 0-indexed, inclusive
};
ll moves(ll x, ll y) {
    ll sum = 0;
    ll cnt = 0;
    while(sum < x && y > 1) {
        sum += y;
        y--;
        cnt++;
    };
    if (sum < x) cnt += x - sum;
    return cnt;
};
void solve(istream& cin, ostream& cout) {
    int n; cin >> n;
    map<string, string> firstOwner;
    set<string> corrupted;
    F(i, 0, n) {
        string user; int f;
        cin >> user >> f;
        F(j, 0, f) {
            string path; cin >> path;
            auto it = firstOwner.find(path);
            if (it == firstOwner.end()) firstOwner.emplace(path, user);
            else if (it->second != user) corrupted.insert(path);
        };
    };
    cout << corrupted.size() << '\n';
    for (const string& path : corrupted) cout << path << '\n';
};
//Constructive problems
// ======================= STRESS HARNESS =======================
#ifdef STRESS
mt19937 rng(12345);                       // change the seed for a fresh batch
int rnd(int lo, int hi) { return uniform_int_distribution<int>(lo, hi)(rng); }
void gen(ostream& cout) {
    cout << 1 << '\n';                    // t
    int n = rnd(1, 6);
    cout << n << '\n';
    F(i, 0, n) cout << rnd(1, 6) << " \n"[i == n - 1];
};
// 2. slow but obviously correct. Same signature as solve, one test case.
void brute(istream& cin, ostream& cout) {
    // exhaustive / O(n^3) / whatever is clearly right
}
// 3. "" means accepted.
//    DIFF MODE (answer is unique): leave exactly as written.
//    VALIDATE MODE ("print any"): ignore ref, re-read `in`, judge `mine` yourself.
string check(const string& in, const string& mine, const string& ref) {
    istringstream A(mine), B(ref);
    string ta, tb;
    while (B >> tb) {
        if (!(A >> ta)) return "output ended early, expected \"" + tb + "\"";
        if (ta != tb)   return "got \"" + ta + "\", want \"" + tb + "\"";
    }
    if (A >> ta) return "extra output \"" + ta + "\"";
    return "";
};
template <class Fn> string runAll(Fn one, const string& in) {
    istringstream is(in); ostringstream os;
    int t; is >> t;
    while (t--) one(is, os);
    return os.str();
};
int main() {
    F(iter, 1, 10001) {
        ostringstream g; gen(g); string in = g.str();
        string mine = runAll(solve, in), ref = runAll(brute, in);
        string why = check(in, mine, ref);
        if (!why.empty()) {
            cout << "FAILED on test " << iter << ": " << why << "\n\n"
                 << "--- input ---\n" << in
                 << "--- yours ---\n" << mine
                 << "--- brute ---\n" << ref;
            return 1;
        };
    };
    cout << "10000 random tests passed\n";
    return 0;
};
#else
int main() {
    ios_base::sync_with_stdio(false);
    cin.tie(NULL);
    cout.tie(NULL);
    int t = 1;
    //cin >> t;
    while (t--) solve(cin, cout);
    return 0;
}
#endif