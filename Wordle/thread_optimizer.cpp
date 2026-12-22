// -pthread -Wl,--stack,16777216

// #define NDEBUG

#pragma GCC optimize("Ofast","unroll-all-loops","omit-frame-pointer","inline","unsafe-math-optimizations")
#pragma GCC option("arch=native","tune=native","no-zero-upper") //Enable AVX
#pragma GCC target("avx2")
#include <x86intrin.h> //AVX/SSE Extensions
#include <bits/stdc++.h> //All main STD libraries

#include "include/words.h"
#include "include/nodes.h"
#include "include/classify.h"
#include "include/restrictions.h"
#include "include/convolutions.h"
#include "include/distributions.h"
#include "include/mutation.h"
#include "include/genetic.h"

using namespace std;

constexpr int MAX_THREADS = 160;
int THREADS = 4;

//Avoid false sharing (cache)
struct alignas(64) PaddedMutex { mutex mtx; };

PaddedMutex threadMutex[MAX_THREADS]; //For global consolidation (lock all threads before consolidation)
PaddedMutex keyMutex[GUESS_POSSIBILITIES]; //For checking arrays (in case other thread may modify it)
PaddedMutex treeMutex; //For adding new data (lock also corresponding mutex dictionary)
//Keep same lock order, to avoid deadlocking (thread->key->tree / tree->key->thread)

constexpr int TIME_PRINT = 200; //seconds*10
double currentProbability; //Global probability
string word = "CARIES"; //Initial word

constexpr int limit = 153;

constexpr int TOTAL_NODES = 20000;
constexpr int NODES_BUFFER = 5000;

int32_t gn_index = 1; //First guess defined
WordNode global_nodes[TOTAL_NODES+NODES_BUFFER];
WordStruct global_words[TOTAL_WORDS];

constexpr int GA_GENERATIONS = 3000;
constexpr int LOCAL_GA_GENS = 200;
constexpr int LOCAL_GA_TOP_AMOUNT = 10;

map<int,vector<WordStruct>> wordSelection;
atomic_bool isRunning = true;
constexpr int64_t earlyStopping_seconds = 36000;

constexpr float KEEP_PROBABILITY = 0.5f; //Keep current guess, decide next subnodes
constexpr float GA_PROBABILITY = 0.3f; //Run GA for X generations
constexpr float WEIGHTED_ENT_PROBABILITY = 1.0f - KEEP_PROBABILITY - GA_PROBABILITY; //Random weighted by entropy

static_assert(WEIGHTED_ENT_PROBABILITY>=0.0f);

void ConsolidateTree(WordNode (&nodes)[], int32_t &tree_index)
{
    //All threads should be locked

    int32_t nIndex = 0;
    
    for (int i=0; i<tree_index; i++)
    {
        if (nodes[i].guess.letters == 0) //Null entry
            continue;
        
        if (i!=nIndex) //Needs consolidation
        {
            //Move node
            nodes[nIndex] = nodes[i];

            //Set parent next_first (if required)
            int32_t parent = nodes[nIndex].parent;
            if (nodes[parent].next_first<0)
                nodes[parent].next_first = nIndex;

            //Set parent cls[p_key]
            int pkey = nodes[nIndex].p_key;
            nodes[parent].cls[pkey].node_index = nIndex;

            //Set children nodes parent
            for (const auto& [key, c] : nodes[nIndex].cls)
            {
                if (c.node_index<0) 
                    continue;
                nodes[c.node_index].parent = nIndex;
            }
        }

        //Remove first reference (set later)
        nodes[nIndex].next_first = -1;

        nIndex++;
    }

    //set new index
    tree_index = nIndex;
}

void RandomTree(WordNode (&local_nodes)[], 
    int32_t local_i, int32_t newnode_i, 
    int32_t &ltree_index, WordStruct (&words)[TOTAL_WORDS],
    mt19937 &rng)
{
    //Node local_i should be copied already outside in newnode_i
    assert(local_i>=0); 
    assert(local_i<TOTAL_NODES+NODES_BUFFER);
    assert(newnode_i>=0); 
    assert(newnode_i<TOTAL_NODES+NODES_BUFFER);

    uniform_real_distribution<float> dist(0.0f, 1.0f);
    float r = dist(rng);

    if (r < KEEP_PROBABILITY)
    {
        //Copy nodes
        int total_next = local_nodes[local_i].next_amount;
        int i_first = local_nodes[local_i].next_first;
        int new_first = ltree_index;
        local_nodes[newnode_i].next_amount = total_next;
        local_nodes[newnode_i].next_first = new_first;

        for (int i=0; i < total_next; i++)
        {
            local_nodes[ltree_index] = local_nodes[i_first+i];
            local_nodes[ltree_index].parent = newnode_i;
            int pkey = local_nodes[ltree_index].p_key;
            local_nodes[newnode_i].cls[pkey].node_index = ltree_index;
            ltree_index++;
        }

        //Call recursive
        for (int i=0; i < total_next; i++)
        {
            RandomTree(local_nodes, i_first+i, new_first+i, ltree_index, words, rng);
        }
        return;
    }
    r-= KEEP_PROBABILITY;

    if (r < WEIGHTED_ENT_PROBABILITY)
    {
        ProbabilisticEntropy(newnode_i, local_nodes, words, ltree_index, rng);
        return;
    }

    //r-= WEIGHTED_ENT_PROBABILITY;
    //if (r < GA_PROBABILITY) // Local Genetic Algorithm
    
    vector<WordStruct> population;
    unordered_map<uint32_t, float> score_dict;
    unordered_set<uint32_t> excluded_words;

    vector<pair<float, WordStruct>> topN_words;

    InitializePopulation(population);

    for (int i=0; i<LOCAL_GA_GENS; i++)
    {
        NextGeneration(population, score_dict, excluded_words, words, local_nodes[newnode_i].level, local_nodes[newnode_i].first);
        KeepBest(topN_words, population, score_dict, LOCAL_GA_TOP_AMOUNT);
    }

    int w_i = uniform_int_distribution<int>(0, LOCAL_GA_TOP_AMOUNT-1)(rng);

    local_nodes[newnode_i].guess = topN_words[w_i].second;
    ClassifyWords(local_nodes[newnode_i], words);

    //Create next nodes
    CreateNextNodes(newnode_i, local_nodes, ltree_index);

    for (const auto& [key, c] : local_nodes[newnode_i].cls)
    {
        int next_n = c.node_index;
        if (next_n<0) continue;

        local_nodes[next_n].first = c.first;
        //Best for next levels
        BestEntropyNodesRecursive(next_n, local_nodes, words, ltree_index);
    }
}

//Mark subtrees for removal (clear guess)
void RemoveTree(WordNode (&nodes)[], int32_t index)
{
    assert(index>=0); 
    assert(index<TOTAL_NODES+NODES_BUFFER);

    for (const auto& [key, c] : nodes[index].cls)
    {
        int next_n = c.node_index;
        if (next_n<0) continue;

        nodes[next_n].guess.letters = 0; //Marked null
        RemoveTree(nodes, next_n);
    }
}


void CopySubtrees(WordNode (&g_nodes)[], WordNode (&l_nodes)[], int32_t g_index, int32_t l_index, int32_t &gtree_index)
{
    assert(g_index>=0); 
    assert(g_index<TOTAL_NODES+NODES_BUFFER);
    assert(l_index>=0); 
    assert(l_index<TOTAL_NODES+NODES_BUFFER);

    //Copy node
    g_nodes[g_index].guess = l_nodes[l_index].guess;
    g_nodes[g_index].forward_dist = l_nodes[l_index].forward_dist;
    g_nodes[g_index].cls = l_nodes[l_index].cls;
    g_nodes[g_index].unordered_cls_keys = l_nodes[l_index].unordered_cls_keys;

    g_nodes[g_index].next_amount = 0; //Created next
    g_nodes[g_index].first = l_nodes[l_index].first;

    CreateNextNodes(g_index, g_nodes, gtree_index);

    for (const auto& [key, c] : g_nodes[g_index].cls)
    {
        int next_l_index = l_nodes[l_index].cls[key].node_index;
        if (next_l_index<0) continue;
        CopySubtrees(g_nodes, l_nodes, c.node_index, next_l_index, gtree_index);
    }
}

bool ImprovesProbability(vector<int16_t> global_dist, WordNode &curr_node, WordNode &newnode)
{
    vector<int16_t> new_dist = global_dist;

    vector<int16_t> diff = DistributionDiff(
            newnode.forward_dist, 
            curr_node.forward_dist);
    
    
    if (new_dist.size() < diff.size()+newnode.level)
        new_dist.resize(diff.size()+newnode.level, 0);
    
    const size_t total = diff.size();
    for (size_t i = 0; i < total; ++i)
        new_dist[newnode.level+i] += diff[i];
    
    vector<double> prev_norm = NormalizeDistribution(global_dist);
    vector<double> new_norm = NormalizeDistribution(new_dist);
    
    double prev_prob = GetProbability(prev_norm, limit);
    double new_prob = GetProbability(new_norm, limit);

    return new_prob < prev_prob; //Better odds 1/X
}

//Function review tree: inputs 2 nodes (local/global), compare recursive: if same word, compare next, else decide
void ReviewTree(WordNode (&local_nodes)[], WordNode (&global_nodes)[], int32_t local_i, int32_t global_i, int32_t &gtree_index, bool locktree=true)
{
    assert(local_i>=0); 
    assert(local_i<TOTAL_NODES+NODES_BUFFER);
    assert(global_i>=0); 
    assert(global_i<TOTAL_NODES+NODES_BUFFER);

    //Locked outside (keyMutex)
    if (local_nodes[local_i].guess.letters == global_nodes[global_i].guess.letters) //Same word
    {
        //Recursive checks
        for (const auto& [key, c] : local_nodes[local_i].cls)
        {
            int next_n = c.node_index;
            if (next_n<0) continue;

            ReviewTree(local_nodes, global_nodes, c.node_index, global_nodes[global_i].cls[key].node_index, gtree_index);
        }
        return;
    }

    //Different word -> decide
    if (!ImprovesProbability(global_nodes[0].forward_dist, global_nodes[global_i], local_nodes[local_i]))
        return;
    
    if (locktree)
        treeMutex.mtx.lock();

    //Check again (in case root was modified by other node)
    if (ImprovesProbability(global_nodes[0].forward_dist, global_nodes[global_i], local_nodes[local_i]))
    {
        vector<int16_t> diff = DistributionDiff(
            local_nodes[local_i].forward_dist, 
            global_nodes[global_i].forward_dist);
        
        //Mark removed (recursive)
        RemoveTree(global_nodes, global_i);

        //Append new tree at end
        CopySubtrees(global_nodes, local_nodes, global_i, local_i, gtree_index);

        //Backward dist
        DistributionBackward(global_nodes[global_i], global_nodes, diff);
    }

    if (locktree)
        treeMutex.mtx.unlock();
}

double GlobalProbability(vector<int16_t> dist)
{
    vector<double> distribution = NormalizeDistribution(dist);

    //Convolve, probability 1/X
    double prob = GetProbability(distribution, limit);

    return prob;
}

int SelectRandomKey(vector<pair<float, int>> weighted_keys, mt19937 &rng)
{
    uniform_real_distribution<float> dist(0.0f, 1.0f);

    if (dist(rng)<0.2f) //Pick random unbiased
    {
        int key_i = uniform_int_distribution<int>(0, weighted_keys.size()-1)(rng);
        return weighted_keys[key_i].second;
    }

    //Pick weighted
    float r = dist(rng);

    auto pos = lower_bound(
        weighted_keys.begin(), weighted_keys.end(), r,
        [](const auto &entry, float value) {
            return entry.first < value;
        });
    assert(pos != weighted_keys.end());

    return pos->second;
}

void Worker(int id)
{
    cerr<<"Start thread "<<id<<endl;
    
    WordStruct local_words[TOTAL_WORDS];
    copy(begin(global_words), end(global_words), begin(local_words));

    ResetWordsNext(local_words); //Remove next levels info

    random_device rd;
    mt19937 rng(rd() ^ (id * 0x9e3779b97f4a7c15ULL));

    int32_t ln_index = 1;
    WordNode local_nodes[TOTAL_NODES+NODES_BUFFER];

    local_nodes[0] = global_nodes[0];
    ClassifyWords(local_nodes[0], local_words);
    CreateNextNodes(0, local_nodes, ln_index);
    
    int sel_shift = id;

    //Initial classify (entropy) -> full greedy in initial pass
    for (const auto& [key, c] : local_nodes[0].cls)
    {
        int next_n = c.node_index;
        if (next_n<0) continue;
        
        local_nodes[next_n].first = c.first;

        if (wordSelection.find(key)==wordSelection.end())
        {
            //Not contained
            BestEntropyNodesRecursive(next_n, local_nodes, local_words, ln_index);
        }
        else
        {
            //Selected word
            assert(local_nodes[next_n].cls.empty());
            local_nodes[next_n].guess = wordSelection[key][sel_shift];
            ClassifyWords(local_nodes[next_n], local_words);

            CreateNextNodes(next_n, local_nodes, ln_index);

            for (const auto& [keysub, csub] : local_nodes[next_n].cls)
            {
                if (csub.node_index<0) continue;

                local_nodes[csub.node_index].first = csub.first;
                BestEntropyNodesRecursive(csub.node_index, local_nodes, local_words, ln_index);
            }

            sel_shift = (sel_shift+1) % THREADS;
        }
        
    }

    DistributionForward(local_nodes[0], local_nodes);

    cerr<<"Thread "<<id<<" initialized"<<endl;

    //Initial probability improve review
    for (const auto& [key, c] : local_nodes[0].cls)
    {
        int next_n = c.node_index;
        if (next_n<0) continue;

        threadMutex[id].mtx.lock();
        keyMutex[key].mtx.lock();
        ReviewTree(local_nodes, global_nodes, c.node_index, global_nodes[0].cls[key].node_index, gn_index);
        keyMutex[key].mtx.unlock();
        threadMutex[id].mtx.unlock();

        if (id==0 && gn_index >= TOTAL_NODES) //Consolidate
        {
            //Lock all threads
            for (auto& padmtx : threadMutex)
                padmtx.mtx.lock();

            treeMutex.mtx.lock();
            cerr<<"Consolidate global tree ("<<gn_index<<"/"<<TOTAL_NODES<<"/"<<(TOTAL_NODES+NODES_BUFFER)<<")... ";
            ConsolidateTree(global_nodes, gn_index);
            cerr<<"Done ("<<gn_index<<")"<<endl;
            treeMutex.mtx.unlock();
            
            //Unlock all threads
            for (auto& padmtx : threadMutex)
                padmtx.mtx.unlock();
        }
    }

    vector<pair<float, int>> weighted_keys;

    int total_keys = local_nodes[0].unordered_cls_keys.size();
    assert(total_keys>0);

    float total_amounts = 0.0f;
    for (int i=0; i<total_keys; i++)
    {
        int key = local_nodes[0].unordered_cls_keys[i];
        int curr_amount = local_nodes[0].cls[key].amount;
        total_amounts += curr_amount;

        weighted_keys.push_back({float(curr_amount), key});
    }

    //Compute cummulative probability
    float cumulative = 0.0f;
    for (int i=0; i<weighted_keys.size(); i++)
    {
        weighted_keys[i].first /= total_amounts;
        cumulative += weighted_keys[i].first;
        weighted_keys[i].first = cumulative;
    }

    cerr<<"Added thread "<<id<<" to tree"<<endl;

    while (isRunning)
    {
        threadMutex[id].mtx.lock();

        //Select random key
        int key = SelectRandomKey(weighted_keys, rng);

        //Generate random tree from key
        int lnode_i = local_nodes[0].cls[key].node_index;
        assert(lnode_i>=0);
        assert(lnode_i<TOTAL_NODES+NODES_BUFFER);
        int32_t new_node_i = ln_index; //First index

        local_nodes[new_node_i] = local_nodes[lnode_i]; //Copy node
        ln_index++;
        RandomTree(local_nodes, lnode_i, new_node_i, ln_index, local_words, rng);

        DistributionForward(local_nodes[new_node_i], local_nodes);

        vector<double> norm_prev_dist = NormalizeDistribution(local_nodes[0].forward_dist);
        double prob_old = GetProbability(norm_prev_dist, limit);

        //Test recursive same tree -> should keep best possible
        ReviewTree(local_nodes, local_nodes, new_node_i, lnode_i, ln_index, false); 

        vector<double> norm_new_dist = NormalizeDistribution(local_nodes[0].forward_dist);
        double prob_new = GetProbability(norm_new_dist, limit);

        if (prob_new < prob_old)
        {
            //lock key before review
            keyMutex[key].mtx.lock();
            ReviewTree(local_nodes, global_nodes, lnode_i, global_nodes[0].cls[key].node_index, gn_index);
            keyMutex[key].mtx.unlock();
        }
        else
        {
            //If no improvement, remove nodes implicitly
            ln_index = new_node_i;
        }

        threadMutex[id].mtx.unlock();

        //Review classify words, probably needs to readjust them (level indexes are modified)
        ClassifyNodesRecursive(local_nodes[lnode_i], local_nodes, local_words);

        //Should not require thread lock, not affected by global consolidation
        if (ln_index >= TOTAL_NODES)
            ConsolidateTree(local_nodes, ln_index);

        if (id==0 && gn_index >= TOTAL_NODES) //Consolidate
        {
            //Lock all threads
            for (auto& padmtx : threadMutex)
                padmtx.mtx.lock();

            treeMutex.mtx.lock();
            cerr<<"Consolidate global tree ("<<gn_index<<"/"<<TOTAL_NODES<<"/"<<(TOTAL_NODES+NODES_BUFFER)<<")... ";
            ConsolidateTree(global_nodes, gn_index);
            cerr<<"Done ("<<gn_index<<")"<<endl;
            treeMutex.mtx.unlock();
            
            //Unlock all threads
            for (auto& padmtx : threadMutex)
                padmtx.mtx.unlock();
        }
    }
}

void ParallelWork() 
{
	vector<thread> threads(max(1, THREADS));
    double lastProbCheck = currentProbability;
    auto lastImprovement = chrono::system_clock::now();

    cerr << "Creating " << THREADS << " Threads..." << endl;
    for (int i=0; i<THREADS; i++)
        threads[i] = thread(Worker, i);

    cerr<<"Done"<<endl;

    int timeCount = 0;
    while (isRunning)
    {
        this_thread::sleep_for(chrono::milliseconds(100));
        timeCount++;

        if (timeCount<TIME_PRINT)
            continue;
        timeCount = 0;

        treeMutex.mtx.lock();

        auto current_time = chrono::system_clock::now();
        auto diff = chrono::duration_cast<chrono::seconds>(current_time - lastImprovement);
        int64_t diff_seconds = diff.count();

        currentProbability = GlobalProbability(global_nodes[0].forward_dist);

        cerr<<fixed<<setprecision(2)<<word<<": current probability = " <<currentProbability<<" ; ";
        cerr<<"time since last improvement = "<<diff_seconds<<"s. ";
        PrintDistributionInfo(global_nodes[0].forward_dist, TOTAL_WORDS);

        if (lastProbCheck > currentProbability)
        {
            //Tree improved
            lastProbCheck = currentProbability;
            lastImprovement = current_time;
            diff_seconds = 0;

            //Save file
            cerr<<"Saving restriction file... ";
            SaveRestrictions(word, global_nodes, "BEST_");
            cerr<<"Done"<<endl;
        }

        treeMutex.mtx.unlock();

        if (diff_seconds>earlyStopping_seconds)
        {
            isRunning = false;
            cerr<<"No improvement in "<<earlyStopping_seconds<<" seconds: stop program"<<endl;
        }
    }

    for (auto&t : threads)
    {
        t.join();
    }
}

int main(int argc, char *argv[])
{
    if (argc > 1) word = argv[1];
    if (argc > 2) THREADS = max(1, atoi(argv[2]));

    if (THREADS > MAX_THREADS)
    {
        cerr<<"Limited amount of threads to "<<MAX_THREADS<<endl;
        THREADS = MAX_THREADS;
    }

    cerr<<"Word: "<<word<<" "<<THREADS<<" threads"<<endl;

    ReadWordFile(global_words);

    //Build initial tree
    StringToWord(word, global_nodes[0].guess);
    ClassifyWords(global_nodes[0], global_words);
    CreateNextNodes(0, global_nodes, gn_index);

    //Find 2nd level words
    int contained_amount = max(1,THREADS/4);

    int total_levels = global_nodes[0].cls.size();
    int current=0;
    for (const auto& [key, c] : global_nodes[0].cls)
    {
        current++;
        //Best entropy contained
        int next_n = c.node_index;
        if (next_n<0) continue;

        global_nodes[next_n].first = c.first;
        vector<pair<float, WordStruct>> topCont = BestEntropyNodesRecursive(next_n, global_nodes, global_words, gn_index, contained_amount);

        cerr<<"Initializing 2nd levels: "<<current<<"/"<<total_levels<<"\r";

        if (THREADS==1) continue; //No place left
        if (c.amount<=3) continue;

        vector<WordStruct> population;
        unordered_map<uint32_t, float> score_dict;
        unordered_set<uint32_t> excluded_words;

        vector<pair<float, WordStruct>> topN_words;

        InitializePopulation(population);

        for (int i=0; i<GA_GENERATIONS; i++)
        {
            NextGeneration(population, score_dict, excluded_words, global_words, 1, c.first);
            KeepBest(topN_words, population, score_dict, THREADS);
        }

        assert(topN_words.size()==THREADS);

        //Combine both arrays
        wordSelection[key] = vector<WordStruct>(THREADS);
        for (int i=0; i<THREADS; i++)
            wordSelection[key][i] = topN_words[i].second;
        for (int i=0; i<topCont.size(); i++)
            wordSelection[key][THREADS-i-1] = topCont[i].second;

    }
    cerr<<"Initializing 2nd levels: "<<total_levels<<"/"<<total_levels<<endl;

    DistributionForward(global_nodes[0], global_nodes);

    currentProbability = GlobalProbability(global_nodes[0].forward_dist);
    cerr<<"Start probability 1/X ("<<limit<<"): "<<fixed<<setprecision(2)<<currentProbability<<" ";
    PrintDistributionInfo(global_nodes[0].forward_dist, TOTAL_WORDS);
    cerr<<endl;

    ParallelWork();
    return 0;
}
