/** TODO - Bug Fixes
         - Schema redesign
**/

/** libraries **/

#define _DEFAULT_SOURCE
#define _BSD_SOURCE
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

/** definitions **/

/* row */

#define UNAME_COL_SIZE 32
#define EMAIL_COL_SIZE 255

typedef struct{
    u_int32_t id;
    char username[UNAME_COL_SIZE + 1];
    char email[EMAIL_COL_SIZE + 1];
} Row;

#define attrSize(Struct, Attribute) sizeof(((Struct*)0)->Attribute)

const u_int32_t ID_SIZE = attrSize(Row, id);
const u_int32_t UNAME_SIZE = attrSize(Row, username);
const u_int32_t EMAIL_SIZE = attrSize(Row, email);
const u_int32_t ID_OFFSET = 0;
const u_int32_t UNAME_OFFSET = ID_OFFSET + ID_SIZE;
const u_int32_t EMAIL_OFFSET = UNAME_OFFSET + UNAME_SIZE;
const u_int32_t ROW_SIZE = ID_SIZE + UNAME_SIZE + EMAIL_SIZE;

/* node */

typedef enum{
    NODE_INTERNAL,
    NODE_LEAF
} NodeType;

/* table */

const u_int32_t PAGE_SIZE = 4096;
#define TABLE_MAX_PAGES 100
#define INVALID_PAGE_NUM UINT32_MAX

typedef struct{
    int fileDescriptor;
    uint32_t fileLength;
    uint32_t numPages;
    void* pages[TABLE_MAX_PAGES];
} Pager;

typedef struct{
    u_int32_t rootPageNum;
    Pager* pager;
} Table;

typedef struct{
    Table* table;
    uint32_t pageNum;
    uint32_t cellNum;
    bool endOfTable;
} Cursor;

// common node header //

const uint32_t NODE_TYPE_SIZE = sizeof(uint8_t);
const uint32_t NODE_TYPE_OFFSET = 0;
const uint32_t IS_ROOT_SIZE = sizeof(uint8_t);
const uint32_t IS_ROOT_OFFSET = NODE_TYPE_OFFSET + NODE_TYPE_SIZE;
const uint32_t PARENT_POINTER_SIZE = sizeof(uint32_t);
const uint32_t PARENT_POINTER_OFFSET = IS_ROOT_OFFSET + IS_ROOT_SIZE;
const uint8_t COMMON_NODE_HEADER_SIZE = NODE_TYPE_SIZE + IS_ROOT_SIZE + PARENT_POINTER_SIZE;

// leaf node header //

const uint32_t LEAF_NODE_NUM_CELLS_SIZE = sizeof(uint32_t);
const uint32_t LEAF_NODE_NUM_CELLS_OFFSET = COMMON_NODE_HEADER_SIZE;
const uint32_t LEAF_NODE_NEXT_LEAF_SIZE = sizeof(uint32_t);
const uint32_t LEAF_NODE_NEXT_LEAF_OFFSET = LEAF_NODE_NUM_CELLS_OFFSET + LEAF_NODE_NUM_CELLS_SIZE;
const uint32_t LEAF_NODE_HEADER_SIZE = COMMON_NODE_HEADER_SIZE + LEAF_NODE_NUM_CELLS_SIZE + LEAF_NODE_NEXT_LEAF_SIZE;

// leaf node body //

const uint32_t LEAF_NODE_KEY_SIZE = sizeof(uint32_t);
const uint32_t LEAF_NODE_KEY_OFFSET = 0;
const uint32_t LEAF_NODE_VALUE_SIZE = ROW_SIZE;
const uint32_t LEAF_NODE_VALUE_OFFSET = LEAF_NODE_KEY_OFFSET + LEAF_NODE_KEY_SIZE;
const uint32_t LEAF_NODE_CELL_SIZE = LEAF_NODE_KEY_SIZE + LEAF_NODE_VALUE_SIZE;
const uint32_t LEAF_NODE_CELL_SPACE = PAGE_SIZE - LEAF_NODE_HEADER_SIZE;
const uint32_t LEAF_NODE_MAX_CELLS = LEAF_NODE_CELL_SPACE / LEAF_NODE_CELL_SIZE;
const uint32_t LEAF_NODE_RIGHT_SPLIT_COUNT = (LEAF_NODE_MAX_CELLS + 1) / 2;
const uint32_t LEAF_NODE_LEFT_SPLIT_COUNT = (LEAF_NODE_MAX_CELLS + 1) - LEAF_NODE_RIGHT_SPLIT_COUNT;

// internal node header //

const uint32_t INTERNAL_NODE_NUM_KEYS_SIZE = sizeof(uint32_t);
const uint32_t INTERNAL_NODE_NUM_KEYS_OFFSET = COMMON_NODE_HEADER_SIZE;
const uint32_t INTERNAL_NODE_RIGHT_CHILD_SIZE = sizeof(uint32_t);
const uint32_t INTERNAL_NODE_RIGHT_CHILD_OFFSET = INTERNAL_NODE_NUM_KEYS_OFFSET + INTERNAL_NODE_NUM_KEYS_SIZE;
const uint32_t INTERNAL_NODE_HEADER_SIZE = COMMON_NODE_HEADER_SIZE + INTERNAL_NODE_NUM_KEYS_SIZE + INTERNAL_NODE_RIGHT_CHILD_SIZE;

// internal node body //

const uint32_t INTERNAL_NODE_KEY_SIZE = sizeof(uint32_t);
const uint32_t INTERNAL_NODE_CHILD_SIZE = sizeof(uint32_t);
const uint32_t INTERNAL_NODE_CELL_SIZE = INTERNAL_NODE_CHILD_SIZE + INTERNAL_NODE_KEY_SIZE;
const uint32_t INTERNAL_NODE_MAX_CELLS = 3;

// other //

typedef enum{
    EXECUTE_SUCCESS,
    EXECUTE_TABLE_FULL,
    EXECUTE_DUPLICATE_KEY
} ExecuteResult;

typedef struct{
    char* buffer;
    size_t bufferLen;
    ssize_t inputLen;
} InputBuffer;

typedef enum{
    META_COMMAND_SUCCESS,
    META_COMMAND_UNRECOGNISED
} MetaCommandResult;

typedef enum{
    PREPARE_SUCCESS,
    PREPARE_UNRECOGNISED,
    PREPARE_SYNTAX_ERROR,
    PREPARE_TOO_LONG,
    PREPARE_NEG_ID
} PrepareResult;

typedef enum{
    STATEMENT_INSERT,
    STATEMENT_SELECT
} StatementType;

typedef struct{
    StatementType type;
    Row rowToInsert;
} Statement;

/*** code ***/

void* getPage(Pager* pager, uint32_t pageNum){
    if(pageNum >= TABLE_MAX_PAGES){
        printf("ERROR - Page number excedes maximum nuber of pages: %d > %d", pageNum, TABLE_MAX_PAGES);
        exit(EXIT_FAILURE);
    }
 
    if(pager->pages[pageNum] == NULL){
        void* page = malloc(PAGE_SIZE);
        uint32_t numPages = pager->fileLength / PAGE_SIZE;
 
        if(pager->fileLength % PAGE_SIZE){
            numPages += 1;
        }
 
        if(pageNum <= numPages){
            lseek(pager->fileDescriptor, pageNum * PAGE_SIZE, SEEK_SET);
            ssize_t bytesRead = read(pager->fileDescriptor, page, PAGE_SIZE);
            if(bytesRead == -1){
                printf("ERROR - Problem reading file: %d\n", errno);
                exit(EXIT_FAILURE);
            }
        }
        pager->pages[pageNum] = page;
        if(pageNum >= pager->numPages){
            pager->numPages = pageNum + 1;
        }
    }
    return pager->pages[pageNum];
}

/** common node fields **/

NodeType getNodeType(void* node){
    uint8_t value = *((uint8_t*)(node + NODE_TYPE_OFFSET));
    return (NodeType)value;
}
void setNodeType(void* node, NodeType type){
    uint8_t value = type;
    *((uint8_t*)(node + NODE_TYPE_OFFSET)) = value;
}

bool isRootNode(void* node){
    uint8_t value = *((uint8_t*)(node + IS_ROOT_OFFSET));
    return (bool)value;
}

void setNodeRoot(void* node, bool isRoot){
    uint8_t value = isRoot;
    *((uint8_t*)(node + IS_ROOT_OFFSET)) = value;
}

/** leaf node fields **/

uint32_t* leafNodeNumCells(void* node){
    return node + LEAF_NODE_NUM_CELLS_OFFSET;
}

void* leafNodeCell(void* node, uint32_t cellNum){
    return node + LEAF_NODE_HEADER_SIZE + cellNum * LEAF_NODE_CELL_SIZE;
}

uint32_t* leafNodeKey(void* node, uint32_t cellNum){
    return leafNodeCell(node, cellNum);
}

void* leafNodeValue(void* node, uint32_t cellNum){
    return leafNodeCell(node, cellNum) + LEAF_NODE_KEY_SIZE;
}

uint32_t* leafNodeNextLeaf(void* node){
    return node + LEAF_NODE_NEXT_LEAF_OFFSET;
}

void initLeafNode(void* node){
    setNodeType(node, NODE_LEAF);
    setNodeRoot(node, false);
    *leafNodeNumCells(node) = 0;
    *leafNodeNextLeaf(node) = 0;
}

/** internal node field **/

uint32_t* internalNodeNumKeys(void* node){
    return node + INTERNAL_NODE_NUM_KEYS_OFFSET;
}

uint32_t* internalNodeRightChild(void* node){
    return node + INTERNAL_NODE_RIGHT_CHILD_OFFSET;
}

uint32_t* internalNodeCell(void* node, uint32_t cellNum){
    return node + INTERNAL_NODE_HEADER_SIZE + cellNum * INTERNAL_NODE_CELL_SIZE;
}

uint32_t* internalNodeChild(void* node, uint32_t childNum){
    uint32_t numKeys = *internalNodeNumKeys(node);
    if(childNum > numKeys){
        printf("ERROR - Tried to access childNum %d > numKeys %d\n", childNum, numKeys);
        exit(EXIT_FAILURE);
    }else if(childNum == numKeys){
        uint32_t* rightChild = internalNodeRightChild(node);
        if(*rightChild == INVALID_PAGE_NUM){
            printf("ERROR - Tried to access right child of node, but was invalid page\n");
            exit(EXIT_FAILURE);
        }
        return rightChild;
    }else{
        uint32_t* child = internalNodeCell(node, childNum);
        if(*child == INVALID_PAGE_NUM){
            printf("ERROR - Tried to access child %d of node, but was invalid page\n", childNum);
            exit(EXIT_FAILURE);
        }
        return child;
    }
}


uint32_t* internalNodeKey(void* node, uint32_t keyNum){
    return (void*)internalNodeCell(node, keyNum) + INTERNAL_NODE_CHILD_SIZE;
}

uint32_t internalNodeFindChild(void* node, uint32_t key){
    uint32_t numKeys = *internalNodeNumKeys(node);
 
    uint32_t minIndex = 0;
    uint32_t maxIndex = numKeys;
 
    while(minIndex != maxIndex){
        uint32_t index = (minIndex + maxIndex) / 2;
        uint32_t keyToRight = *internalNodeKey(node, index);
        if(keyToRight >= key){
            maxIndex = index;
        }else{
            minIndex = index + 1;
        }
    }
 
    return minIndex;
}

void updateInternalNodeKey(void* node, uint32_t oldKey, uint32_t newKey){
    uint32_t oldChildIndex = internalNodeFindChild(node, oldKey);
    *internalNodeKey(node, oldChildIndex) = newKey;
}

void initInternalNode(void* node){
    setNodeType(node, NODE_INTERNAL);
    setNodeRoot(node, false);
    *internalNodeNumKeys(node) = 0;
    *internalNodeRightChild(node) = INVALID_PAGE_NUM;
}

/** common node operations**/

uint32_t getNodeMaxKey(Pager* pager, void* node){
    if(getNodeType(node) == NODE_LEAF){
        return *leafNodeKey(node, *leafNodeNumCells(node) - 1);
    }
    void* rightChild = getPage(pager, *internalNodeRightChild(node));
    return getNodeMaxKey(pager, rightChild);
}

uint32_t* nodeParent(void* node){ return node + PARENT_POINTER_OFFSET; }

/** pager **/

Pager* pagerOpen(const char* filename){
    int fd = open(filename, O_RDWR | O_CREAT, S_IWUSR | S_IRUSR);

    if(fd == -1){
        printf("ERROR - Unable to open file\n");
        exit(EXIT_FAILURE);
    }

    off_t fileLength = lseek(fd, 0, SEEK_END);
    
    Pager* pager = malloc(sizeof(Pager));
    pager->fileDescriptor = fd;
    pager->fileLength = fileLength;
    pager->numPages = (fileLength / PAGE_SIZE);

    if(fileLength % PAGE_SIZE != 0){
        printf("ERROR - DB file corrupted\n");
        exit(EXIT_FAILURE);
    }

    for(u_int32_t i = 0; i < TABLE_MAX_PAGES; i++){
        pager->pages[i] = NULL;
    }

    return pager;
}

void pagerFlush(Pager* pager, uint32_t pageNum){
    if(pager->pages[pageNum] == NULL){
        printf("ERROR - Tried to flush null page");
        exit(EXIT_FAILURE);
    }

    off_t offset = lseek(pager->fileDescriptor, pageNum * PAGE_SIZE, SEEK_SET);

    if(offset == -1){
        printf("ERROR - Error seeking: %d\n", errno);
        exit(EXIT_FAILURE);
    }
    ssize_t bytesWritten = write(pager->fileDescriptor, pager->pages[pageNum], PAGE_SIZE);

    if(bytesWritten == -1){
        printf("ERROR - Write failed: %d\n", errno);
        exit(EXIT_FAILURE);
    }
}

uint32_t getUnusedPageNum(Pager* pager){ return pager->numPages; }

/** row operations **/

void* cursorValue(Cursor* cursor){
    u_int32_t pageNum = cursor->pageNum;
    void* page = getPage(cursor->table->pager, pageNum);
    return leafNodeValue(page, cursor->cellNum);
}

void serializeRow(Row* source, void* desination){
    memcpy(desination + ID_OFFSET, &(source->id), ID_SIZE);
    strncpy(desination + UNAME_OFFSET, source->username, UNAME_SIZE);
    strncpy(desination + EMAIL_OFFSET, source->email, EMAIL_SIZE);
}

void deserializeRow(void* source, Row* desination){
    memcpy(&(desination->id), source + ID_OFFSET, ID_SIZE);
    memcpy(&(desination->username), source + UNAME_OFFSET, UNAME_SIZE);
    memcpy(&(desination->email), source + EMAIL_OFFSET, EMAIL_SIZE);
}

/** node operations **/

void createNewRoot(Table* table, uint32_t rightChildPageNum){
    void* root = getPage(table->pager, table->rootPageNum);
    void* rightChild = getPage(table->pager, rightChildPageNum);
    uint32_t leftChildPageNum = getUnusedPageNum(table->pager);
    void* leftChild = getPage(table->pager, leftChildPageNum);

    if(getNodeType(root) == NODE_INTERNAL){
        void* child;
        for(uint32_t i = 0; i < *internalNodeNumKeys(root); i++){
            child = getPage(table->pager, *internalNodeChild(root, i));
            *nodeParent(child) = leftChildPageNum;
        }
        child = getPage(table->pager, *internalNodeRightChild(root));
        *nodeParent(child) = leftChildPageNum;
    }


    memcpy(leftChild, root, PAGE_SIZE);
    setNodeRoot(leftChild, false);

    initInternalNode(root);
    setNodeRoot(root, true);
    *internalNodeNumKeys(root) = 1;
    *internalNodeChild(root, 0) = leftChildPageNum;
    uint32_t leftChildMaxKey = getNodeMaxKey(table->pager, leftChild);
    *internalNodeKey(root, 0) = leftChildMaxKey;
    *internalNodeRightChild(root) = rightChildPageNum;
    *nodeParent(leftChild) = table->rootPageNum;
    *nodeParent(rightChild) = table->rootPageNum;
}

Cursor* leafNodeFind(Table* table, uint32_t pageNum, uint32_t key){
    void* node = getPage(table->pager, pageNum);
    uint32_t numCells = *leafNodeNumCells(node);

    Cursor* cursor = malloc(sizeof(Cursor));
    cursor->table = table;
    cursor->pageNum = pageNum;

    uint32_t minIndex = 0;
    uint32_t pastMaxIndex = numCells;

    while (pastMaxIndex != minIndex){
        uint32_t index = (minIndex + pastMaxIndex) / 2;
        uint32_t keyAtIndex = *leafNodeKey(node, index);
        if(key == keyAtIndex){
            cursor->cellNum = index;
            return cursor;
        }
        if(key < keyAtIndex){
            pastMaxIndex = index;
        }else{
            minIndex = index + 1;
        }
    }
    cursor->cellNum = minIndex;
    return cursor;
}

Cursor* internalNodeFind(Table* table, uint32_t pageNum, uint32_t key){
    void* node = getPage(table->pager, pageNum);
 
    uint32_t childIndex = internalNodeFindChild(node, key);
    uint32_t childNum = *internalNodeChild(node, childIndex);
    void* child = getPage(table->pager, childNum);
    switch (getNodeType(child)){
        case NODE_LEAF  :
            return leafNodeFind(table, childNum, key);
        case NODE_INTERNAL  :
            return internalNodeFind(table, childNum, key);
    }
    printf("ERROR - Unknown node type\n");
    exit(EXIT_FAILURE);
}

void internalNodeSplitInsert(Table* table, uint32_t parentPageNum, uint32_t childPageNum);

void internalNodeInsert(Table* table, uint32_t parentPageNum, uint32_t childPageNum){
    void* parent = getPage(table->pager, parentPageNum);
    void* child = getPage(table->pager, childPageNum);
    uint32_t childMaxKey = getNodeMaxKey(table->pager, child);
    uint32_t index = internalNodeFindChild(parent, childMaxKey);

    uint32_t origNumKeys = *internalNodeNumKeys(parent);

    if(origNumKeys >= INTERNAL_NODE_MAX_CELLS){
        internalNodeSplitInsert(table, parentPageNum, childPageNum);
        return;
    }

    uint32_t rightChildPageNum = *internalNodeRightChild(parent);
    if(rightChildPageNum == INVALID_PAGE_NUM){
        *internalNodeRightChild(parent) = childPageNum;
        return;
    }
    void* rightChild = getPage(table->pager, rightChildPageNum);
    *internalNodeNumKeys(parent) = origNumKeys + 1;

    if(childMaxKey > getNodeMaxKey(table->pager, rightChild)){
        *internalNodeChild(parent, origNumKeys) = rightChildPageNum;
        *internalNodeKey(parent, origNumKeys) = getNodeMaxKey(table->pager, rightChild);
        *internalNodeRightChild(parent) = childPageNum;
    }else{
        for(uint32_t i = origNumKeys; i > index; i--){
            void* destination = internalNodeCell(parent, i);
            void* source = internalNodeCell(parent, i - 1);
            memcpy(destination, source, INTERNAL_NODE_CELL_SIZE);
        }
        *internalNodeChild(parent, index) = childPageNum;
        *internalNodeKey(parent, index) = childMaxKey;
    }
}

void internalNodeSplitInsert(Table* table, uint32_t parentPageNum, uint32_t childPageNum){
    uint32_t oldPageNum = parentPageNum;
    void* oldNode = getPage(table->pager, parentPageNum);
    uint32_t oldMax = getNodeMaxKey(table->pager, oldNode);
 
    void* child = getPage(table->pager, childPageNum);
    uint32_t childMax = getNodeMaxKey(table->pager, child);
 
    uint32_t newPageNum = getUnusedPageNum(table->pager);
    void* newNode = getPage(table->pager, newPageNum);
    initInternalNode(newNode);
 
    uint32_t splittingRoot = isRootNode(oldNode);
 
    void* parent;
 
    if(splittingRoot){
        createNewRoot(table, newPageNum);
        parent = getPage(table->pager, table->rootPageNum);
 
        oldPageNum = *internalNodeChild(parent, 0);
        oldNode = getPage(table->pager, oldPageNum);
    }else{
        parent = getPage(table->pager, *nodeParent(oldNode));
    }
    uint32_t* oldNumKeys = internalNodeNumKeys(oldNode);
    uint32_t curPageNum = *internalNodeRightChild(oldNode);
    void* cur = getPage(table->pager, curPageNum);
 
    internalNodeInsert(table, newPageNum, curPageNum);
    *nodeParent(cur) = newPageNum;
    *internalNodeRightChild(oldNode) = INVALID_PAGE_NUM;
 
    for(int i = INTERNAL_NODE_MAX_CELLS - 1; i > INTERNAL_NODE_MAX_CELLS / 2; i--){
        curPageNum = *internalNodeChild(oldNode, i);
        cur = getPage(table->pager, curPageNum);
        internalNodeInsert(table, newPageNum, curPageNum);
        *nodeParent(cur) = newPageNum;
        (*oldNumKeys)--;
    }
    *internalNodeRightChild(oldNode) = *internalNodeChild(oldNode, *oldNumKeys - 1);
    (*oldNumKeys)--;
 
    uint32_t maxAfterSplit = getNodeMaxKey(table->pager, oldNode);
    uint32_t destinationPageNum = childMax < maxAfterSplit ? oldPageNum : newPageNum;
 
    internalNodeInsert(table, destinationPageNum, childPageNum);
    *nodeParent(child) = destinationPageNum;
 
    updateInternalNodeKey(parent, oldMax, getNodeMaxKey(table->pager, oldNode));
 
    if(!splittingRoot){
        internalNodeInsert(table, *nodeParent(oldNode), newPageNum);
        *nodeParent(newNode) = *nodeParent(oldNode);
    }
}

void leafNodeSplitInsert(Cursor* cursor, uint32_t key, Row* value){
    void* oldNode = getPage(cursor->table->pager, cursor->pageNum);
    uint32_t oldNodeMax = getNodeMaxKey(cursor->table->pager, oldNode);
    uint32_t newPageNum = getUnusedPageNum(cursor->table->pager);
    void* newNode = getPage(cursor->table->pager, newPageNum);
    initLeafNode(newNode);
    *nodeParent(newNode) = *nodeParent(oldNode);
    *leafNodeNextLeaf(newNode) = *leafNodeNextLeaf(oldNode);
    *leafNodeNextLeaf(oldNode) = newPageNum;

    for(int32_t i = LEAF_NODE_MAX_CELLS; i >= 0; i--){
        void* destinationNode;
        if(i >= LEAF_NODE_LEFT_SPLIT_COUNT){
            destinationNode = newNode;
        }else{
            destinationNode = oldNode;
        }
        uint32_t indexInNode = i % LEAF_NODE_LEFT_SPLIT_COUNT;
        void* destination = leafNodeCell(destinationNode, indexInNode);

        if(i == cursor->cellNum){
            serializeRow(value, leafNodeValue(destinationNode, indexInNode));
            *leafNodeKey(destinationNode, indexInNode) = key;
        }else if(i > cursor->cellNum){
            memcpy(destination, leafNodeCell(oldNode, i - 1), LEAF_NODE_CELL_SIZE);
        }else{
            memcpy(destination, leafNodeCell(oldNode, i), LEAF_NODE_CELL_SIZE);
        }
    }
    *(leafNodeNumCells(oldNode)) = LEAF_NODE_LEFT_SPLIT_COUNT;
    *(leafNodeNumCells(newNode)) = LEAF_NODE_RIGHT_SPLIT_COUNT;

    if(isRootNode(oldNode)){
        return createNewRoot(cursor->table, newPageNum);
    }else{
        uint32_t parentPageNum = *nodeParent(oldNode);
        uint32_t newMax = getNodeMaxKey(cursor->table->pager, oldNode);
        void* parent = getPage(cursor->table->pager, parentPageNum);

        updateInternalNodeKey(parent, oldNodeMax, newMax);
        internalNodeInsert(cursor->table, parentPageNum, newPageNum);
        return;
    }
}

void leafNodeInsert(Cursor* cursor, uint32_t key, Row* value){
    void* node = getPage(cursor->table->pager, cursor->pageNum);

    uint32_t numCells = *leafNodeNumCells(node);
    if(numCells >= LEAF_NODE_MAX_CELLS){
        leafNodeSplitInsert(cursor, key, value);
        return;
    }
    if(cursor->cellNum < numCells){
        for(uint32_t i = numCells; i > cursor->cellNum; i--){
            memcpy(leafNodeCell(node, i), leafNodeCell(node, i - 1), LEAF_NODE_CELL_SIZE);
        }
    }

    *(leafNodeNumCells(node)) += 1;
    *(leafNodeKey(node, cursor->cellNum)) = key;
    serializeRow(value, leafNodeValue(node, cursor->cellNum));
}

/** cursor **/

Cursor* tableFind(Table* table, uint32_t key){
    uint32_t rootPageNum = table->rootPageNum;
    void* rootNode = getPage(table->pager, rootPageNum);

    if(getNodeType(rootNode) == NODE_LEAF){
        return leafNodeFind(table, rootPageNum, key);
    }else{
        return internalNodeFind(table, rootPageNum, key);
    }
}

void cursorAdvance(Cursor* cursor){
    uint32_t pageNum = cursor->pageNum;
    void* node = getPage(cursor->table->pager, pageNum);

    cursor->cellNum += 1;
    if(cursor->cellNum >= (*leafNodeNumCells(node))){
        uint32_t nextPageNum = *leafNodeNextLeaf(node);
        if(nextPageNum == 0){
            cursor->endOfTable = true;
        }else{
            cursor->pageNum = nextPageNum;
            cursor->cellNum = 0;
        }
    }
}

/** table **/

Cursor* tableStart(Table* table){
    Cursor* cursor = tableFind(table, 0);

    void* node = getPage(table->pager, cursor->pageNum);
    uint32_t numCells = *leafNodeNumCells(node);
    cursor->endOfTable = (numCells == 0);

    return cursor;
}

Table* dbOpen(const char* filename){
    Pager* pager = pagerOpen(filename);

    Table* table = (Table*)malloc(sizeof(Table));
    table->pager = pager;
    table->rootPageNum = 0;

    if(pager->numPages == 0){
        void* rootNode = getPage(pager, 0);
        initLeafNode(rootNode);
        setNodeRoot(rootNode, true);
    }
    
    return table;
}

void dbClose(Table* table){
    Pager* pager = table->pager;

    for(uint32_t i = 0; i < pager->numPages; i++){
        if(pager->pages[i] == NULL){
            continue;
        }
        pagerFlush(pager, i);
        free(pager->pages[i]);
        pager->pages[i] = NULL;
    }
    
    int result = close(pager->fileDescriptor);
    if(result == -1){
        printf("ERROR - Could not close file\n");
        exit(EXIT_FAILURE);
    }
    for(uint32_t i = 0; i < TABLE_MAX_PAGES; i++){
        void* page = pager->pages[i];
        if(page){
            free(page);
            pager->pages[i] = NULL;
        }
    }
    free(pager);
    free(table);
}

/** input buffer **/

InputBuffer* newInputBuffer(){
    InputBuffer* inputBuffer = malloc(sizeof(InputBuffer));

    inputBuffer->buffer = NULL;
    inputBuffer->bufferLen = 0;
    inputBuffer->inputLen = 0;

    return inputBuffer;
}

void closeInputBuffer(InputBuffer* inputBuffer){
    free(inputBuffer->buffer);
    free(inputBuffer);
}

/** terminal **/

void printPrompt(){ printf("db > "); }

void printRow(Row* row){
    printf("(%d, %s, %s)\n", row->id, row->username, row->email);
}

void readInput(InputBuffer* Inputbuffer){
    ssize_t bytesRead = getline(&(Inputbuffer->buffer), &(Inputbuffer->bufferLen), stdin);

    if(bytesRead <= 0){
        printf("ERROR - Error reading input\n");
        exit(EXIT_FAILURE);
    }

    Inputbuffer->inputLen = bytesRead - 1;
    Inputbuffer->buffer[bytesRead - 1] = 0;
}

/** statements **/

PrepareResult prepareInsert(InputBuffer* inputBuffer, Statement* statement){
    statement->type = STATEMENT_INSERT;

    strtok(inputBuffer->buffer, " ");
    char * idStr = strtok(NULL, " ");
    char * uname = strtok(NULL, " ");
    char * email = strtok(NULL, " ");

    if(idStr == NULL || uname == NULL || email == NULL){
        return PREPARE_SYNTAX_ERROR;
    }

    int id = atoi(idStr);
    if(id < 0){
        return PREPARE_NEG_ID;
    }
    if(strlen(uname) > UNAME_COL_SIZE){
        return PREPARE_TOO_LONG;
    }
    if(strlen(email) > EMAIL_COL_SIZE){
        return PREPARE_TOO_LONG;
    }

    statement->rowToInsert.id = id;
    strcpy(statement->rowToInsert.username, uname);
    strcpy(statement->rowToInsert.email, email);

    return PREPARE_SUCCESS;
} 

PrepareResult prepareStatement(InputBuffer* inputBuffer, Statement* statement){
    if(strncmp(inputBuffer->buffer, "insert", 6) == 0){
        return prepareInsert(inputBuffer, statement);
    }
    if(strcmp(inputBuffer->buffer, "select") == 0){
        statement->type = STATEMENT_SELECT;
        return PREPARE_SUCCESS;
    }
    return PREPARE_UNRECOGNISED;
}

ExecuteResult executeInsert(Statement* statement, Table* table){
    void* node = getPage(table->pager, table->rootPageNum);
    uint32_t numCells = (*leafNodeNumCells(node));

    Row* rowToInsert = &(statement->rowToInsert);
    uint32_t keyToInsert = rowToInsert->id;
    Cursor* cursor = tableFind(table, keyToInsert);

    if(cursor->cellNum < numCells){
        uint32_t keyAtIndex = *leafNodeKey(node, cursor->cellNum);
        if(keyAtIndex == keyToInsert){
            return EXECUTE_DUPLICATE_KEY;
        }
    }

    leafNodeInsert(cursor, rowToInsert->id, rowToInsert);
    free(cursor);

    return EXECUTE_SUCCESS;
}

ExecuteResult executeSelect(Statement* statement, Table* table){
    Cursor* cursor = tableStart(table);
 
    Row row;
    while(!(cursor->endOfTable)){
        deserializeRow(cursorValue(cursor), &row);
        printRow(&row);
        cursorAdvance(cursor);
    }
 
    free(cursor);
 
    return EXECUTE_SUCCESS;
}

ExecuteResult executeStatement(Statement* statement, Table* table){
    switch (statement->type){
        case (STATEMENT_INSERT):
            return executeInsert(statement, table);
        case (STATEMENT_SELECT):
            return executeSelect(statement, table);
    }
    printf("ERROR - Unknown statement type\n");
    exit(EXIT_FAILURE);
}

/** meta commands **/

void printConstants(){
    printf("ROW_SIZE: %d\n", ROW_SIZE);
    printf("COMMON_NODE_HEADER_SIZE: %d\n", COMMON_NODE_HEADER_SIZE);
    printf("LEAF_NODE_HEADER_SIZE: %d\n", LEAF_NODE_HEADER_SIZE);
    printf("LEAF_NODE_CELL_SIZE: %d\n", LEAF_NODE_CELL_SIZE);
    printf("LEAF_NODE_CELL_SPACE: %d\n", LEAF_NODE_CELL_SPACE);
    printf("LEAF_NODE_MAX_CELLS: %d\n", LEAF_NODE_MAX_CELLS);
}

void indent(uint32_t level){
    for(uint32_t i = 0; i < level; i++){
        printf("    ");
    }
}

void printTree(Pager* pager, uint32_t pageNum, uint32_t indentLevel){
    void* node = getPage(pager, pageNum);
    uint32_t numKeys, child;

    switch (getNodeType(node)){
        case (NODE_LEAF):
            numKeys = *leafNodeNumCells(node);
            indent(indentLevel);
            printf("- leaf (size %d)\n", numKeys);
            for(uint32_t i = 0; i < numKeys; i++){
                indent(indentLevel + 1);
                printf("- %d\n", *leafNodeKey(node, i));
            }
            break;
        case (NODE_INTERNAL):
            numKeys = *internalNodeNumKeys(node);
            indent(indentLevel);
            printf(" - internal (size %d)\n", numKeys);
            if(numKeys > 0){
                for(uint32_t i = 0; i < numKeys; i++){
                    child = *internalNodeChild(node, i);
                    printTree(pager, child, indentLevel + 1);

                    indent(indentLevel + 1);
                    printf("- key %d\n", *internalNodeKey(node, i));
                }
                child = *internalNodeRightChild(node);
                printTree(pager, child, indentLevel + 1);
            }
        break;
    }
}

MetaCommandResult doMetaCommand(InputBuffer* inputBuffer, Table* table){
    if(strcmp(inputBuffer->buffer, ".exit") == 0){
        closeInputBuffer(inputBuffer);
        dbClose(table);
        exit(EXIT_SUCCESS);
    }else if(strcmp(inputBuffer->buffer, ".btree") == 0){
        printf("Tree:\n");
        printTree(table->pager, 0, 0);
        return META_COMMAND_SUCCESS;
    }else if(strcmp(inputBuffer->buffer, ".constants") == 0){
        printf("Constants: \n");
        printConstants();
        return META_COMMAND_SUCCESS;
    }else{
        return META_COMMAND_UNRECOGNISED;
    }
}

/** main **/

int main(int argc, char* argv[]){
    if(argc < 2){
        printf("ERROR - Must supply a DB Filename\n");
        exit(EXIT_FAILURE);
    }

    char* filename = argv[1];
    Table* table = dbOpen(filename);

    InputBuffer* inputBuffer = newInputBuffer();
    while (1){
        printPrompt();
        readInput(inputBuffer);
        if(inputBuffer->buffer[0] == '.'){
            switch(doMetaCommand(inputBuffer, table)){
                case (META_COMMAND_SUCCESS):
                    continue;
                case (META_COMMAND_UNRECOGNISED):
                    printf("ERROR - Unrecognised meta command %s\n", inputBuffer->buffer);
                    continue;
            }
        }

        Statement statement;
        switch (prepareStatement(inputBuffer, &statement)){
            case (PREPARE_SUCCESS):
                break;
            case(PREPARE_SYNTAX_ERROR):
                printf("ERROR - Statement could not be parsed\n");
                continue;
            case(PREPARE_TOO_LONG):
                printf("ERROR - Provided string is too long\n");
                continue;
            case(PREPARE_NEG_ID):
                printf("ERROR - ID is negative\n");
                continue;
            case (PREPARE_UNRECOGNISED):
                printf("ERROR - Unknown keyword at start of %s\n", inputBuffer->buffer);
                continue;
        }

        switch (executeStatement(&statement, table)){
            case(EXECUTE_SUCCESS):
                printf("Executed\n");
                break;
            case(EXECUTE_TABLE_FULL):
                printf("ERROR - Table full\n");
                break;
            case(EXECUTE_DUPLICATE_KEY):
                printf("ERROR - Duplicate key\n");
                break;
        }
    }
}
