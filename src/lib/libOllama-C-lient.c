/*
 ============================================================================
 Name        : libOllama-C-lient.c
 Author      : L. (lucho-a.github.io)
 Copyright   : GNU General Public License v3.0
 Description : C file
 ============================================================================
 */

#include "libOllama-C-lient.h"

#include <stdio.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <ctype.h>
#include <sys/poll.h>

#define BUFFER_SIZE_1K				(1024)
#define BUFFER_SIZE_2K				(1024*2)
#define BUFFER_SIZE_16K				(1024*16)
#define BUFFER_SIZE_1M				(1024*1024)

typedef struct Message{
	char *userMessage;
	char *assistantMessage;
	struct Message *nextMessage;
}Message;

SSL_CTX *oclSslCtx=NULL;
int oclSslError=0;
bool oclCanceled=false;

typedef struct _ocl{
	char srvAddr[512];
	int srvPort;
	int socketConnectTimeout;
	int socketSendTimeout;
	int socketRecvTimeout;
	char apiKey[1024];
	char model[512];
	char think[16];
	int keepalive;
	double temp;
	int repeat_last_n;
	double repeat_penalty;
	int seed;
	int top_k;
	double top_p;
	double min_p;
	int num_predict;
	int maxHistoryCtx;
	int maxTokensCtx;
	Message *rootContextMessages;
	Message *rootStaticContextMessages;
	int contContextMessages;
	char *systemRole;
	char *staticContextFile;
	char *contextFile;
	char *tools;
	struct _ocl_response *ocl_resp;
}OCl;

struct _ocl_response{
	char *thoughts;
	char *content;
	char *response;
	int contTools;
	char toolCalls[512][512];
	char error[BUFFER_SIZE_1K];
	double loadDuration;
	double promptEvalDuration;
	double evalDuration;
	double totalDuration;
	int promptEvalCount;
	int promptEvalCachedCount;
	int evalCount;
	double tokensPerSec;
	bool done;
};

static void sfree(void *p){
	free(p);
	p=NULL;
}

int OCl_parse_string(char **stringTo, char const *stringFrom){
	if(stringFrom==NULL) return OCL_RETURN_OK;
	int cont=0, contEsc=0;
	for(size_t i=0;i<strlen(stringFrom);i++){
		switch(stringFrom[i]){
		case '\"':
		case '\n':
		case '\f':
		case '\t':
		case '\r':
		case '\\':
			contEsc++;
			break;
		default:
			break;
		}
	}
	if(*stringTo) sfree(*stringTo);
	*stringTo=malloc(strlen(stringFrom)+contEsc+1);
	memset(*stringTo,0,strlen(stringFrom)+contEsc+1);
	for(size_t i=0;i<strlen(stringFrom);i++,cont++){
		switch(stringFrom[i]){
		case '\"':
			(*stringTo)[cont]='\\';
			(*stringTo)[++cont]='\"';
			break;
		case '\n':
			(*stringTo)[cont]='\\';
			(*stringTo)[++cont]='n';
			break;
		case '\f':
			(*stringTo)[cont]='\\';
			(*stringTo)[++cont]='f';
			break;
		case '\t':
			(*stringTo)[cont]='\\';
			(*stringTo)[++cont]='t';
			break;
		case '\r':
			(*stringTo)[cont]='\\';
			(*stringTo)[++cont]='r';
			break;
		case '\\':
			(*stringTo)[cont]='\\';
			(*stringTo)[++cont]='\\';
			break;
		default:
			(*stringTo)[cont]=stringFrom[i];
			break;
		}
	}
	(*stringTo)[cont]=0;
	return OCL_RETURN_OK;
}

char * OCL_get_response(OCl *ocl){ return ocl->ocl_resp->content;}
char * OCL_get_response_thoughts(OCl *ocl){ return ocl->ocl_resp->thoughts;}
int OCL_get_response_tools(OCl *ocl, char ***tools){
	if(ocl->ocl_resp->contTools==0) return 0;
	*tools=(char **) malloc(ocl->ocl_resp->contTools * sizeof(char *));
	memset(*tools, 0, ocl->ocl_resp->contTools * sizeof(char *));
	for(int i=0;i<ocl->ocl_resp->contTools;i++){
		(*tools)[i]=malloc(512);
		memset((*tools)[i],0,512);
		snprintf((*tools)[i],512-1,ocl->ocl_resp->toolCalls[i]);
	}
	return ocl->ocl_resp->contTools;
}
double OCL_get_response_load_duration(const OCl *ocl){ return ocl->ocl_resp->loadDuration;}
double OCL_get_response_prompt_eval_duration(const OCl *ocl){ return ocl->ocl_resp->promptEvalDuration;}
double OCL_get_response_eval_duration(const OCl *ocl){ return ocl->ocl_resp->evalDuration;}
double OCL_get_response_total_duration(const OCl *ocl){ return ocl->ocl_resp->totalDuration;}
int OCL_get_response_prompt_eval_count(const OCl *ocl){ return ocl->ocl_resp->promptEvalCount;}
int OCL_get_response_prompt_eval_cached_count(const OCl *ocl){ return ocl->ocl_resp->promptEvalCachedCount;}
int OCL_get_response_eval_count(const OCl *ocl){ return ocl->ocl_resp->evalCount;}
double OCL_get_response_tokens_per_sec(const OCl *ocl){ return ocl->ocl_resp->tokensPerSec;}
int OCL_get_response_chars_content(const OCl *ocl){ return strlen(ocl->ocl_resp->content);}
long int OCL_get_response_size(const OCl *ocl){ return strlen(ocl->ocl_resp->response);}

int OCl_set_server_addr(OCl *ocl, const char *serverAddr){
	if(serverAddr!=NULL && strcmp(serverAddr,"")!=0) snprintf(ocl->srvAddr,512,"%s",serverAddr);
	return OCL_RETURN_OK;
}

static int OCl_set_server_port(OCl *ocl, const char *serverPort){
	if(serverPort!=NULL && strcmp(serverPort,"")!=0){
		char *tail=NULL;
		ocl->srvPort=strtol(serverPort, &tail, 10);
		if(ocl->srvPort<1||ocl->srvPort>65535|| tail[0]!=0) return OCL_ERR_PORT;
	}
	return OCL_RETURN_OK;
}

int OCl_set_apiKey(OCl *ocl, const char *apiKey){
	snprintf(ocl->apiKey,1024,"%s",apiKey);
	return OCL_RETURN_OK;
}

int OCl_set_model(OCl *ocl, const char *model){
	snprintf(ocl->model,512,"%s",model);
	return OCL_RETURN_OK;
}

int OCl_set_think(OCl *ocl,const char *think){
	if(strcmp(think,"false")==0 || strcmp(think,"true")==0){
		snprintf(ocl->think,16,"%s", think);
	}else{
		snprintf(ocl->think,16,"\"%s\"", think);
	}
	return OCL_RETURN_OK;
}

static int OCl_set_keepalive(OCl *ocl, char const *keepalive){
	if(keepalive!=NULL && strcmp(keepalive,"")!=0){
		char *tail=NULL;
		ocl->keepalive=strtol(keepalive,&tail,10);
		if(ocl->keepalive<1 || tail[0]!=0) return OCL_ERR_KEEP_ALIVE;
	}
	return OCL_RETURN_OK;
}

int OCl_set_role(OCl *ocl, const char *role){
	sfree(ocl->systemRole);
	ocl->systemRole=malloc(1);
	ocl->systemRole[0]=0;
	OCl_parse_string(&(ocl->systemRole), role);
	return OCL_RETURN_OK;
}

static int OCl_set_connect_timeout(OCl *ocl, char const *connectto){
	if(connectto!=NULL && strcmp(connectto,"")!=0){
		char *tail=NULL;
		ocl->socketConnectTimeout=strtol(connectto, &tail, 10);
		if(ocl->socketConnectTimeout<1||tail[0]!=0) return OCL_ERR_SOCKET_CONNECTION_TIMEOUT_NOT_VALID;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_send_timeout(OCl *ocl, char const *sendto){
	if(sendto!=NULL && strcmp(sendto,"")!=0){
		char *tail=NULL;
		ocl->socketSendTimeout=strtol(sendto, &tail, 10);
		if(ocl->socketSendTimeout<1||tail[0]!=0) return OCL_ERR_SOCKET_SEND_TIMEOUT_NOT_VALID;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_recv_timeout(OCl *ocl, char const *recvto){
	if(recvto!=NULL && strcmp(recvto,"")!=0){
		char *tail=NULL;
		ocl->socketRecvTimeout=strtol(recvto, &tail, 10);
		if(ocl->socketRecvTimeout<1||tail[0]!=0) return OCL_ERR_SOCKET_RECV_TIMEOUT_NOT_VALID;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_temp(OCl *ocl, char const *temp){
	if(temp!=NULL && strcmp(temp,"")!=0){
		char *tail=NULL;
		ocl->temp=strtod(temp,&tail);
		if(ocl->temp<0.0 || tail[0]!=0) return OCL_ERR_TEMP;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_repeat_last_n(OCl *ocl, char const *repeat_last_n){
	if(repeat_last_n!=NULL && strcmp(repeat_last_n,"")!=0){
		char *tail=NULL;
		ocl->repeat_last_n=strtol(repeat_last_n,&tail,10);
		if(ocl->repeat_last_n < -1 || tail[0]!=0) return OCL_ERR_REPEAT_LAST_N;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_repeat_penalty(OCl *ocl, char const *repeat_penalty){
	if(repeat_penalty!=NULL && strcmp(repeat_penalty,"")!=0){
		char *tail=NULL;
		ocl->repeat_penalty=strtod(repeat_penalty,&tail);
		if(ocl->repeat_penalty<0.0 || tail[0]!=0) return OCL_ERR_REPEAT_PENALTY;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_seed(OCl *ocl, char const *seed){
	if(seed!=NULL && strcmp(seed,"")!=0){
		char *tail=NULL;
		ocl->seed=strtol(seed,&tail,10);
		if(ocl->seed<0 || tail[0]!=0) return OCL_ERR_SEED;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_top_k(OCl *ocl, char const *top_k){
	if(top_k!=NULL && strcmp(top_k,"")!=0){
		char *tail=NULL;
		ocl->top_k=strtol(top_k,&tail,10);
		if(ocl->top_k<0 || tail[0]!=0) return OCL_ERR_TOP_K;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_top_p(OCl *ocl, char const *top_p){
	if(top_p!=NULL && strcmp(top_p,"")!=0){
		char *tail=NULL;
		ocl->top_p=strtod(top_p,&tail);
		if(ocl->top_p<0 || tail[0]!=0) return OCL_ERR_TOP_P;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_min_p(OCl *ocl, char const *min_p){
	if(min_p!=NULL && strcmp(min_p,"")!=0){
		char *tail=NULL;
		ocl->min_p=strtod(min_p,&tail);
		if(ocl->min_p<0 || tail[0]!=0) return OCL_ERR_MIN_P;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_num_predict(OCl *ocl, char const *num_predict){
	if(num_predict!=NULL && strcmp(num_predict,"")!=0){
		char *tail=NULL;
		ocl->num_predict=strtol(num_predict,&tail,10);
		if(ocl->num_predict < -1 || tail[0]!=0) return OCL_ERR_NUM_PREDICT;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_max_history_ctx(OCl *ocl, char const *maxHistoryCtx){
	if(maxHistoryCtx!=NULL && strcmp(maxHistoryCtx,"")!=0){
		char *tail=NULL;
		ocl->maxHistoryCtx=strtol(maxHistoryCtx,&tail,10);
		if(ocl->maxHistoryCtx<0 || tail[0]!=0) return OCL_ERR_MAX_HISTORY_CTX;
	}
	return OCL_RETURN_OK;
}

static int OCl_set_max_tokens_ctx(OCl *ocl, char const *maxTokensCtx){
	if(maxTokensCtx!=NULL && strcmp(maxTokensCtx,"")!=0){
		char *tail=NULL;
		ocl->maxTokensCtx=strtol(maxTokensCtx,&tail,10);
		if(ocl->maxTokensCtx<0 || tail[0]!=0) return OCL_ERR_MAX_TOKENS_CTX;
	}
	return OCL_RETURN_OK;
}

int OCl_init(){
	oclSslError=0;
	SSL_library_init();
	ERR_load_crypto_strings();
	if((oclSslCtx=SSL_CTX_new(TLS_client_method()))==NULL) return OCL_ERR_SSL_CONTEXT;
	SSL_CTX_set_verify(oclSslCtx, SSL_VERIFY_PEER, NULL);
	if(!SSL_CTX_set_default_verify_paths(oclSslCtx)){
		oclSslError=ERR_get_error();
		OCl_shutdown();
		return OCL_ERR_SSL_CERT_PATH_NOT_FOUND;
	}
	oclCanceled=false;
	return OCL_RETURN_OK;
}

static int OCl_flush_static_context(OCl *ocl){
	while(ocl->rootStaticContextMessages!=NULL){
		Message *temp=ocl->rootStaticContextMessages;
		ocl->rootStaticContextMessages=temp->nextMessage;
		sfree(temp->userMessage);
		sfree(temp->assistantMessage);
		sfree(temp);
	}
	ocl->rootStaticContextMessages=0;
	return OCL_RETURN_OK;
}

int OCl_flush_context(OCl *ocl){
	while(ocl->rootContextMessages!=NULL){
		Message *temp=ocl->rootContextMessages;
		ocl->rootContextMessages=temp->nextMessage;
		sfree(temp->userMessage);
		sfree(temp->assistantMessage);
		sfree(temp);
	}
	ocl->contContextMessages=0;
	return OCL_RETURN_OK;
}

int OCl_shutdown(){
	SSL_CTX_free(oclSslCtx);
	oclSslCtx = NULL;
	return OCL_RETURN_OK;
}

int OCl_free(OCl *ocl){
	if(!ocl) return OCL_RETURN_OK;
	OCl_flush_context(ocl);
	OCl_flush_static_context(ocl);
	sfree(ocl->rootContextMessages);
	sfree(ocl->rootStaticContextMessages);
	sfree(ocl->staticContextFile);
	sfree(ocl->contextFile);
	sfree(ocl->systemRole);
	sfree(ocl->tools);
	sfree(ocl->ocl_resp->thoughts);
	sfree(ocl->ocl_resp->content);
	sfree(ocl->ocl_resp->response);
	sfree(ocl->ocl_resp);
	sfree(ocl);
	return OCL_RETURN_OK;
}

static void create_new_static_context_message(OCl *ocl, char *userMessage, char *assistantMessage){
	Message *newMessage=malloc(sizeof(Message));
	newMessage->userMessage=malloc(strlen(userMessage)+1);
	snprintf(newMessage->userMessage,strlen(userMessage)+1,"%s",userMessage);
	newMessage->assistantMessage=malloc(strlen(assistantMessage)+1);
	snprintf(newMessage->assistantMessage,strlen(assistantMessage)+1,"%s",assistantMessage);
	Message *temp=ocl->rootStaticContextMessages;
	if(temp!=NULL){
		while(temp->nextMessage!=NULL) temp=temp->nextMessage;
		temp->nextMessage=newMessage;
	}else{
		ocl->rootStaticContextMessages=newMessage;
	}
	newMessage->nextMessage=NULL;
}

static void create_new_context_message(OCl *ocl, char *userMessage, char *assistantMessage){
	Message *newMessage=malloc(sizeof(Message));
	newMessage->userMessage=malloc(strlen(userMessage)+1);
	snprintf(newMessage->userMessage,strlen(userMessage)+1,"%s",userMessage);
	newMessage->assistantMessage=malloc(strlen(assistantMessage)+1);
	snprintf(newMessage->assistantMessage,strlen(assistantMessage)+1,"%s",assistantMessage);
	if(ocl->rootContextMessages!=NULL){
		if(ocl->contContextMessages>=ocl->maxHistoryCtx){
			Message *temp=ocl->rootContextMessages->nextMessage;
			sfree(ocl->rootContextMessages->userMessage);
			sfree(ocl->rootContextMessages->assistantMessage);
			sfree(ocl->rootContextMessages);
			ocl->rootContextMessages=temp;
		}
		Message *temp=ocl->rootContextMessages;
		if(temp!=NULL){
			while(temp->nextMessage!=NULL) temp=temp->nextMessage;
			temp->nextMessage=newMessage;
		}else{
			ocl->rootContextMessages=newMessage;
		}
	}else{
		ocl->rootContextMessages=newMessage;
	}
	newMessage->nextMessage=NULL;
	ocl->contContextMessages++;
}

static int OCl_import_static_context(OCl *ocl){
	if(ocl->staticContextFile){
		FILE *f=fopen(ocl->staticContextFile,"r");
		if(f==NULL) return OCL_ERR_OPENING_STATIC_CTX_FILE;
		size_t len=0, i=0;
		ssize_t chars=0;
		char *line=NULL, *userMessage=NULL,*assistantMessage=NULL;
		while((chars=getline(&line, &len, f))!=-1){
			if(strstr(line,"\t")==NULL){
				sfree(line);
				fclose(f);
				return OCL_ERR_CONTEXT_FILE_CORRUPTED;
			}
			userMessage=malloc(chars+1);
			memset(userMessage,0,chars+1);
			for(i=0;line[i]!='\t' && i<strlen(line) ;i++) userMessage[i]=line[i];
			int index=0;
			assistantMessage=malloc(chars+1);
			memset(assistantMessage,0,chars+1);
			for(i++;line[i]!='\n';i++,index++) assistantMessage[index]=line[i];
			create_new_static_context_message(ocl, userMessage, assistantMessage);
			sfree(userMessage);
			sfree(assistantMessage);
		}
		sfree(line);
		fclose(f);
	}
	return OCL_RETURN_OK;
}

static int OCl_import_context(OCl *ocl){
	if(ocl->contextFile){
		FILE *f=fopen(ocl->contextFile,"a+");
		if(f==NULL) return OCL_ERR_OPENING_CTX_FILE;
		size_t len=0, i=0;
		int rows=0, initPos=0;
		ssize_t chars=0;
		char *line=NULL, *userMessage=NULL,*assistantMessage=NULL;
		while((getline(&line, &len, f))!=-1) rows++;
		if(rows>ocl->maxHistoryCtx) initPos=rows-ocl->maxHistoryCtx;
		rewind(f);
		int contRows=0;
		while((chars=getline(&line, &len, f))!=-1){
			if(rows>0){
				if(strstr(line,"\t")==NULL){
					sfree(line);
					fclose(f);
					return OCL_ERR_CONTEXT_FILE_CORRUPTED;
				}
				if(contRows>=initPos){
					userMessage=malloc(chars+1);
					memset(userMessage,0,chars+1);
					for(i=0;line[i]!='\t' && i<strlen(line) ;i++) userMessage[i]=line[i];
					int index=0;
					assistantMessage=malloc(chars+1);
					memset(assistantMessage,0,chars+1);
					for(i++;line[i]!='\n';i++,index++) assistantMessage[index]=line[i];
					create_new_context_message(ocl, userMessage, assistantMessage);
					sfree(userMessage);
					sfree(assistantMessage);
				}
				contRows++;
			}
		}
		sfree(line);
		fclose(f);
	}
	return OCL_RETURN_OK;
}

static int OCl_import_system_role(OCl *ocl, const char *roleFile){
	if(roleFile){
		FILE *f=fopen(roleFile,"r");
		if(f==NULL) return OCL_ERR_OPENING_ROLE_FILE;
		size_t len=0;
		ssize_t chars=0;
		ocl->systemRole=malloc(BUFFER_SIZE_1M);
		memset(ocl->systemRole,0,BUFFER_SIZE_1M);
		char *line=NULL;
		char *role=malloc(BUFFER_SIZE_1M);
		memset(role,0,BUFFER_SIZE_1M);
		while((chars=getline(&line, &len, f))!=-1){
			strncat(role, line, BUFFER_SIZE_1M - 1);
		}
		sfree(line);
		OCl_set_role(ocl,role);
		sfree(role);
		fclose(f);
	}
	return OCL_RETURN_OK;
}

static int OCl_import_tools(OCl *ocl, const char *toolsFile){
	if(toolsFile){
		FILE *f=fopen(toolsFile,"r");
		if(f==NULL) return OCL_ERR_OPENING_TOOLS_FILE;
		size_t len=0;
		ssize_t chars=0;
		int cont=0;
		char *line=NULL;
		ocl->tools=malloc(BUFFER_SIZE_1M);
		memset(ocl->tools,0,BUFFER_SIZE_1M);
		while((chars=getline(&line, &len, f))!=-1){
			for(int i=0;i<chars;i++){
				if(isprint(line[i])) ocl->tools[cont++]=line[i];
			}
		}
		sfree(line);
		fclose(f);
	}
	return OCL_RETURN_OK;
}

int OCl_get_instance(OCl **ocl, const char *serverAddr, const char *serverPort, const char *socketConnTo, 
		const char *socketSendTo,const char *socketRecvTo, const char *apiKey, const char *model
		, const char *think, const char *keepAlive, const char *systemRole, const char *systemRoleFile
		,const char *maxContextMsg, const char *temp
		, const char *repeat_last_n, const char *repeat_penalty, const char *seed
		, const char *top_k, const char *top_p, const char *min_p,const char *num_predict, const char *maxTokensCtx
		,const char *contextFile, const char *contextStaticFile, const char *toolsFile){
	*ocl=malloc(sizeof(OCl));
	int retVal=0;
	(*ocl)->contextFile=NULL;
	(*ocl)->staticContextFile=NULL;
	(*ocl)->rootContextMessages=NULL;
	(*ocl)->rootStaticContextMessages=NULL;
	(*ocl)->systemRole=NULL;
	(*ocl)->tools=NULL;
	(*ocl)->ocl_resp=malloc(sizeof(struct _ocl_response));
	(*ocl)->ocl_resp->thoughts=malloc(BUFFER_SIZE_1M);
	(*ocl)->ocl_resp->thoughts[0]=0;
	(*ocl)->ocl_resp->content=malloc(BUFFER_SIZE_1M);
	(*ocl)->ocl_resp->content[0]=0;
	(*ocl)->ocl_resp->response=malloc(BUFFER_SIZE_1M);
	(*ocl)->ocl_resp->response[0]=0;
	(*ocl)->ocl_resp->contTools=0;
	for(int i=0;i<512;i++) memset((*ocl)->ocl_resp->toolCalls[i],0,512);
	memset((*ocl)->ocl_resp->error,0,BUFFER_SIZE_1K);
	(*ocl)->contContextMessages=0;
	OCl_set_server_addr(*ocl, OCL_OLLAMA_SERVER_ADDR);
	OCl_set_server_port(*ocl, OCL_OLLAMA_SERVER_PORT);
	OCl_set_connect_timeout(*ocl, OCL_SOCKET_CONNECT_TIMEOUT_S);
	OCl_set_send_timeout(*ocl, OCL_SOCKET_SEND_TIMEOUT_S);
	OCl_set_recv_timeout(*ocl, OCL_SOCKET_RECV_TIMEOUT_S);
	OCl_set_apiKey(*ocl, OCL_API_KEY);
	OCl_set_model(*ocl, OCL_MODEL);
	OCl_set_think(*ocl, "false");
	OCl_set_keepalive(*ocl, OCL_KEEPALIVE_S);
	OCl_set_temp(*ocl, OCL_TEMP);
	OCl_set_repeat_last_n(*ocl, OCL_REPEAT_LAST_N);
	OCl_set_repeat_penalty(*ocl, OCL_REPEAT_PENALTY);
	OCl_set_seed(*ocl, OCL_SEED);
	OCl_set_top_k(*ocl, OCL_TOP_K);
	OCl_set_top_p(*ocl, OCL_TOP_P);
	OCl_set_min_p(*ocl, OCL_MIN_P);
	OCl_set_num_predict(*ocl, OCL_NUM_PREDICT);
	OCl_set_max_history_ctx(*ocl, OCL_MAX_HISTORY_CTX);
	OCl_set_max_tokens_ctx(*ocl, OCL_MAX_TOKENS_CTX);
	OCl_set_role(*ocl, OCL_SYSTEM_ROLE);
	OCl_set_role(*ocl, systemRole);
	(*ocl)->ocl_resp->loadDuration=0.0;
	(*ocl)->ocl_resp->promptEvalDuration=0.0;
	(*ocl)->ocl_resp->evalDuration=0.0;
	(*ocl)->ocl_resp->totalDuration=0.0;
	(*ocl)->ocl_resp->promptEvalCount=0;
	(*ocl)->ocl_resp->evalCount=0;
	(*ocl)->ocl_resp->tokensPerSec=0.0;
	(*ocl)->ocl_resp->done=false;
	OCl_set_server_addr(*ocl, serverAddr);
	if((retVal=OCl_set_server_port(*ocl, serverPort))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_connect_timeout(*ocl, socketConnTo))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_send_timeout(*ocl, socketSendTo))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_recv_timeout(*ocl, socketRecvTo))!=OCL_RETURN_OK) return retVal;
	OCl_set_apiKey(*ocl, apiKey);
	OCl_set_model(*ocl, model);
	OCl_set_think(*ocl, think);
	if((retVal=OCl_set_keepalive(*ocl, keepAlive))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_temp(*ocl, temp))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_repeat_last_n(*ocl, repeat_last_n))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_repeat_penalty(*ocl, repeat_penalty))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_seed(*ocl, seed))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_top_k(*ocl, top_k))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_top_p(*ocl, top_p))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_min_p(*ocl, min_p))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_num_predict(*ocl, num_predict))!=OCL_RETURN_OK) return retVal;;
	if((retVal=OCl_set_max_history_ctx(*ocl, maxContextMsg))!=OCL_RETURN_OK) return retVal;
	if((retVal=OCl_set_max_tokens_ctx(*ocl, maxTokensCtx))!=OCL_RETURN_OK) return retVal;
	if(systemRoleFile){
		if((retVal=OCl_import_system_role(*ocl, systemRoleFile))!=OCL_RETURN_OK) return retVal;
	}
	if(contextStaticFile){
		(*ocl)->staticContextFile=malloc(strlen(contextStaticFile)+1);
		memset((*ocl)->staticContextFile,0,strlen(contextStaticFile)+1);
		snprintf((*ocl)->staticContextFile,strlen(contextStaticFile)+1,"%s",contextStaticFile);
		if((retVal=OCl_import_static_context(*ocl))!=OCL_RETURN_OK) return retVal;
	}
	if(contextFile){
		(*ocl)->contextFile=malloc(strlen(contextFile)+1);
		memset((*ocl)->contextFile,0,strlen(contextFile)+1);
		snprintf((*ocl)->contextFile,strlen(contextFile)+1,"%s",contextFile);
		if((retVal=OCl_import_context(*ocl))!=OCL_RETURN_OK) return retVal;
	}
	if(toolsFile){
		if((retVal=OCl_import_tools(*ocl, toolsFile))!=OCL_RETURN_OK) return retVal;
	}else{
		(*ocl)->tools=malloc(1);
		memset((*ocl)->tools,0,1);
	}
	return OCL_RETURN_OK;
}

static void clean_ssl(SSL *ssl){
	SSL_free_buffers(ssl);
	SSL_certs_clear(ssl);
	SSL_clear(ssl);
	SSL_shutdown(ssl);
	SSL_free(ssl);
	ssl=NULL;
}

int OCl_save_message(OCl *ocl, char *userMessage, char *assistantMessage){
	if(ocl->contextFile){
		FILE *f=fopen(ocl->contextFile,"a");
		if(f==NULL) return OCL_ERR_OPENING_FILE;
		fprintf(f,"%s\t%s\n",userMessage,assistantMessage);
		fclose(f);
	}
	return OCL_RETURN_OK;
}

char * OCL_error_handling(OCl *ocl, int error){
	static char error_hndl[BUFFER_SIZE_2K]="";
	switch(error){
	case OCL_ERR_MALLOC:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Malloc() error: %s", strerror(errno));
		break;
	case OCL_ERR_REALLOC:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Realloc() error: %s", strerror(errno));
		break;
	case OCL_ERR_GETTING_HOST_INFO:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error getting host info: %s", strerror(errno));
		break;
	case OCL_ERR_SOCKET_CREATION:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error creating socket: %s", strerror(errno));
		break;
	case OCL_ERR_SOCKET_CONNECTION:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error connecting socket: %s", strerror(errno));
		break;
	case OCL_ERR_SOCKET_CONNECTION_TIMEOUT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Socket connection time out ");
		break;
	case OCL_ERR_SSLCTX_NULL:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: SSL context null: %s (Did you call OCL_init()?). SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_SSL_CONTEXT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error creating SSL context: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_SSL_CERT_NOT_FOUND:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: SSL cert. not found: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_SSL_CERT_PATH_NOT_FOUND:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: SSL cert. path not found: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_SSL_FD:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: SSL fd error: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_SSL_CONNECT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: SSL Connection error: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_POLLOUT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: pollout  error: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_SEND_TIMEOUT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Sending packet time out ");
		break;
	case OCL_ERR_SENDING_PACKETS:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Sending packet error. SSL Error: %s", ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_POLLIN:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: pollin  error: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_RECV_TIMEOUT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Receiving packet time out: %s. SSL Error: %s", strerror(errno),ERR_error_string(oclSslError, NULL));
		break;
	case OCL_ERR_RECEIVING_PACKETS:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Receiving packet error: %s. SSL Error: %s", strerror(errno),ERR_error_string(ERR_get_error(), NULL));
		break;
	case OCL_ERR_RESPONSE_MESSAGE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error message into JSON ");
		break;
	case OCL_ERR_PARTIAL_RESPONSE_RECV:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Partial response received ");
		break;
	case OCL_ERR_ZEROBYTESSENT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Zero bytes sent. Try again...");
		break;
	case OCL_ERR_ZEROBYTESRECV:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Zero bytes received. Try again...");
		break;
	case OCL_ERR_MODEL_FILE_NOT_FOUND:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Model file not found ");
		break;
	case OCL_ERR_OPENING_STATIC_CTX_FILE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error importing static context file: %s", strerror(errno));
		break;
	case OCL_ERR_OPENING_CTX_FILE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error importing context file: %s", strerror(errno));
		break;
	case OCL_ERR_CONTEXT_FILE_CORRUPTED:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Context file corrupted ");
		break;
	case OCL_ERR_OPENING_TOOLS_FILE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error importing tools file: %s", strerror(errno));
		break;
	case OCL_ERR_IMAGE_FILE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error opening image file: %s", strerror(errno));
		break;
	case OCL_ERR_CERT_FILE_NOT_FOUND:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Cert. file not found ");
		break;
	case OCL_ERR_OPENING_FILE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error opening file: %s", strerror(errno));
		break;
	case OCL_ERR_OPENING_ROLE_FILE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error opening role file: %s", strerror(errno));
		break;
	case OCL_ERR_NO_HISTORY_CONTEXT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: No message to save ");
		break;
	case OCL_ERR_CONTEXT_MSGS:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: 'Max. Context Message' value out-of-boundaries. ");
		break;
	case OCL_ERR_SERVICE_UNAVAILABLE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Service unavailable: %s", ocl->ocl_resp->error);
		break;
	case OCL_ERR_GETTING_MODELS:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error getting models ");
		break;
	case OCL_ERR_LOADING_MODEL:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error loading model: %s", ocl->ocl_resp->error);
		break;
	case OCL_ERR_UNLOADING_MODEL:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Error unloading model ");
		break;
	case OCL_ERR_SERVER_ADDR:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Server address not valid ");
		break;
	case OCL_ERR_PORT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Port not valid ");
		break;
	case OCL_ERR_KEEP_ALIVE:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Keep alive value not valid ");
		break;
	case OCL_ERR_TEMP:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Temperature value not valid ");
		break;
	case OCL_ERR_REPEAT_LAST_N:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Repeat_last_n value not valid ");
		break;
	case OCL_ERR_REPEAT_PENALTY:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Repeat_penalty value not valid ");
		break;
	case OCL_ERR_SEED:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Seed value not valid ");
		break;
	case OCL_ERR_TOP_K:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Top_k value not valid ");
		break;
	case OCL_ERR_TOP_P:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Top_p value not valid ");
		break;
	case OCL_ERR_MIN_P:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Min_p value not valid ");
		break;
	case OCL_ERR_NUM_PREDICT:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Num_predict value not valid ");
		break;
	case OCL_ERR_MAX_HISTORY_CTX:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Max. message context value not valid ");
		break;
	case OCL_ERR_MAX_TOKENS_CTX:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Max. tokens context value not valid ");
		break;
	case OCL_ERR_SOCKET_CONNECTION_TIMEOUT_NOT_VALID:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Connection Timeout value not valid ");
		break;
	case OCL_ERR_SOCKET_SEND_TIMEOUT_NOT_VALID:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Send Timeout value not valid ");
		break;
	case OCL_ERR_SOCKET_RECV_TIMEOUT_NOT_VALID:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Recv. Timeout value not valid ");
		break;
	case OCL_ERR_RESPONSE_SPEED_NOT_VALID:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Response Speed value not valid ");
		break;
	case OCL_ERR_MSG_FOUND:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: %s", ocl->ocl_resp->error);
		break;
	case OCL_ERR_UNKNOWN:
	default:
		snprintf(error_hndl, BUFFER_SIZE_2K,"OCl ERROR: Unknown. Errno: %s ", strerror(errno));
		break;
	}
	return error_hndl;
}

static bool get_string_from_token(char const *text, char const *token, char *result, char endChar, char endCharAlt){
	memset(result, 0,1024);
	char *content=strstr(text,token);
	if(!content) return false;
	int cont=0;
	while(content!=NULL){
		size_t i=0, len=strlen(token);
		for(i=len;(content[i]!=endChar && content[i]!=endCharAlt);i++){
			if(content[i]=='\\'){
				result[cont++]=content[i];
				result[cont++]=content[++i];
				continue;
			}
			result[cont++]=content[i];
		}
		content[0]='X';
		content=strstr(content,token);
	}
	return true;
}

static int create_connection(const char *srvAddr, int srvPort, int socketConnectTimeout){
	static char ollamaServerIp[INET_ADDRSTRLEN]="";
	struct addrinfo hints, *res;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family=AF_INET;
	hints.ai_socktype=SOCK_STREAM;
	if(getaddrinfo(srvAddr, NULL, &hints, &res)!=0) return OCL_ERR_GETTING_HOST_INFO;
	struct sockaddr_in const *ipv4=(struct sockaddr_in *)res->ai_addr;
	void const *addr=&(ipv4->sin_addr);
	inet_ntop(res->ai_family, addr, ollamaServerIp, sizeof(ollamaServerIp));
	freeaddrinfo(res);
	int socketConn=0;
	struct sockaddr_in serverAddress;
	serverAddress.sin_family=AF_INET;
	serverAddress.sin_port=htons(srvPort);
	serverAddress.sin_addr.s_addr=inet_addr(ollamaServerIp);
	if((socketConn=socket(AF_INET, SOCK_STREAM, 0))<0) return OCL_ERR_SOCKET_CREATION;
	int socketFlags=fcntl(socketConn, F_GETFL, 0);
	fcntl(socketConn, F_SETFL, socketFlags | O_NONBLOCK);
	struct timeval tvConnectionTo;
	int retVal=connect(socketConn, (struct sockaddr *) &serverAddress, sizeof(serverAddress));
	if(retVal<0 && errno!=EINPROGRESS) return OCL_ERR_SOCKET_CONNECTION;
	fd_set wFdset;
	FD_ZERO(&wFdset);
	FD_SET(socketConn, &wFdset);
	tvConnectionTo.tv_sec=socketConnectTimeout;
	tvConnectionTo.tv_usec=0;
	if((retVal=select(socketConn+1,NULL,&wFdset,NULL,&tvConnectionTo))<=0){
		close(socketConn);
		if(retVal==0) return OCL_ERR_SOCKET_CONNECTION_TIMEOUT;
		return retVal;
	}
	socklen_t len = sizeof(retVal);
	getsockopt(socketConn, SOL_SOCKET, SO_ERROR, &retVal, &len);
	if(retVal!=0){
		errno=retVal;
		return OCL_ERR_SOCKET_CONNECTION;
	}
	fcntl(socketConn, F_SETFL, socketFlags & ~O_NONBLOCK);
	return socketConn;
}

static int send_message(OCl *ocl, char const *payload, void (*callback)(const char *, bool, int)){
	oclSslError=0;
	int socketConn=create_connection(ocl->srvAddr, ocl->srvPort, ocl->socketConnectTimeout);
	if(socketConn<=0) return socketConn;
	if(oclSslCtx==NULL) return OCL_ERR_SSLCTX_NULL;
	SSL *sslConn=NULL;
	if((sslConn=SSL_new(oclSslCtx))==NULL){
		clean_ssl(sslConn);
		return OCL_ERR_SSL_CONTEXT;
	}
	if(!SSL_set_fd(sslConn, socketConn)){
		clean_ssl(sslConn);
		return OCL_ERR_SSL_FD;
	}
	SSL_set_connect_state(sslConn);
	SSL_set_tlsext_host_name(sslConn, ocl->srvAddr);
	int retVal=0;
	if((retVal=SSL_connect(sslConn))<1){
		oclSslError=ERR_get_error();
		clean_ssl(sslConn);
		return OCL_ERR_SSL_CONNECT;
	}
	struct pollfd po[1];
	po[0].fd=socketConn;
	po[0].events=POLLOUT;
	size_t totalBytesSent=0;
	while(totalBytesSent<strlen(payload)){
		retVal=poll(po,1,ocl->socketSendTimeout*1000);
		if (retVal<=0){
			clean_ssl(sslConn);
			close(socketConn);
			if(retVal==0) return OCL_ERR_SEND_TIMEOUT;
			return OCL_ERR_POLLOUT;
		}
		if(po[0].revents && POLLOUT) totalBytesSent+=SSL_write(sslConn, payload+totalBytesSent, strlen(payload)-totalBytesSent);
	}
	ssize_t bytesReceived=0,totalBytesReceived=0;
	ocl->ocl_resp->thoughts[0]=0;
	ocl->ocl_resp->content[0]=0;
	ocl->ocl_resp->response[0]=0;
	for(int i=0;i<512;i++) memset(ocl->ocl_resp->toolCalls[i],0,512);
	memset(ocl->ocl_resp->error,0,BUFFER_SIZE_1K);
	ocl->ocl_resp->done=false;
	long int bufferAssigned=BUFFER_SIZE_1M;
	int reAttempts=0;
	struct pollfd pi[1];
	pi[0].fd=socketConn;
	pi[0].events=POLLIN;
	while(true && !oclCanceled){
		retVal=poll(pi,1,ocl->socketRecvTimeout*1000);
		if (retVal<=0){
			close(socketConn);
			clean_ssl(sslConn);
			if(retVal==0) return OCL_ERR_RECV_TIMEOUT;
			return OCL_ERR_POLLIN;
		}
		if(pi[0].revents && POLLIN){
			char buffer[BUFFER_SIZE_16K]="";
			bytesReceived=SSL_read(sslConn,buffer, BUFFER_SIZE_16K);
			if(bytesReceived<0){
				oclSslError=SSL_get_error(sslConn, bytesReceived);
				clean_ssl(sslConn);
				return OCL_ERR_RECEIVING_PACKETS;
			}
			if(bytesReceived==0) break;
			if(bytesReceived>0){
				reAttempts=0;
				totalBytesReceived+=bytesReceived;
				if(totalBytesReceived>bufferAssigned){
					bufferAssigned*=2;
					ocl->ocl_resp->thoughts=realloc(ocl->ocl_resp->thoughts,bufferAssigned);
					ocl->ocl_resp->response=realloc(ocl->ocl_resp->response,bufferAssigned);
					ocl->ocl_resp->content=realloc(ocl->ocl_resp->content,bufferAssigned);
					if(!ocl->ocl_resp->thoughts || !ocl->ocl_resp->response || !ocl->ocl_resp->content){
						close(socketConn);
						clean_ssl(sslConn);
						return OCL_ERR_REALLOC;
					}
				}
				strncat(ocl->ocl_resp->response,buffer, bufferAssigned-1);
				char token[1024]="";
				if(get_string_from_token(buffer, "\"thinking\":\"", token, '"',0)){
					strncat(ocl->ocl_resp->thoughts,token, bufferAssigned-1);
					if(callback!=NULL) callback(token, ocl->ocl_resp->done, OCL_THINKING_TYPE);
					continue;
				}
				if(get_string_from_token(buffer, "\"tool_calls\":\[", token, ']',0)){
					strncat(ocl->ocl_resp->toolCalls[ocl->ocl_resp->contTools],token,BUFFER_SIZE_1K-1);
					strncat(ocl->ocl_resp->toolCalls[ocl->ocl_resp->contTools],"}}}",BUFFER_SIZE_1K-1);
					ocl->ocl_resp->contTools++;
					if(callback!=NULL) callback(ocl->ocl_resp->toolCalls[ocl->ocl_resp->contTools-1], ocl->ocl_resp->done, OCL_TOOL_TYPE);
					continue;
				}
				if(get_string_from_token(buffer, "\"content\":\"", token, '"',0)){
					if(strstr(buffer,"\"done\":true")!=NULL || strstr(buffer,"\"done\": true")!=NULL) ocl->ocl_resp->done=true;
					if(callback!=NULL) callback(token, ocl->ocl_resp->done, OCL_CONTENT_TYPE);
					strncat(ocl->ocl_resp->content,token, bufferAssigned-1);
					if(ocl->ocl_resp->done){
						char result[128]="";
						if(get_string_from_token(buffer, "\"load_duration\":", result, ',',0)) ocl->ocl_resp->loadDuration=strtod(result,NULL)/1000000000.0;
						if(get_string_from_token(buffer, "\"prompt_eval_duration\":", result, ',',0)) ocl->ocl_resp->promptEvalDuration=strtod(result,NULL)/1000000000.0;
						if(get_string_from_token(buffer, "\"eval_duration\":", result, '}',0)) ocl->ocl_resp->evalDuration=strtod(result,NULL)/1000000000.0;
						if(get_string_from_token(buffer, "\"total_duration\":", result, ',',0)) ocl->ocl_resp->totalDuration=strtod(result,NULL)/1000000000.0;
						if(get_string_from_token(buffer, "\"prompt_eval_count\":", result, ',',0)) ocl->ocl_resp->promptEvalCount=strtol(result,NULL,10);
						if(get_string_from_token(buffer, "\"prompt_eval_cached_count\":", result, ',',0)) ocl->ocl_resp->promptEvalCachedCount=strtol(result,NULL,10);
						if(get_string_from_token(buffer, "\"eval_count\":", result, '}',',')) ocl->ocl_resp->evalCount=strtol(result,NULL,10);
						if(ocl->ocl_resp->evalDuration!=0) ocl->ocl_resp->tokensPerSec=ocl->ocl_resp->evalCount/ocl->ocl_resp->evalDuration;
						break;
					}
					continue;
				}
				if(strstr(ocl->ocl_resp->response,"{\"models\":[{\"")!=NULL){
					if(strstr(ocl->ocl_resp->response,"}}]}")!=NULL) break;
					continue;
				}
				char httpResponse[128]="";
				for(int i=0;buffer[i]!='\r' && buffer[i]!='\n';i++) httpResponse[i]=buffer[i];
				if(strstr(httpResponse, "HTTP/1.1 5")){
					snprintf(ocl->ocl_resp->error,BUFFER_SIZE_1K,"%s", httpResponse);
					close(socketConn);
					clean_ssl(sslConn);
					return OCL_ERR_SERVICE_UNAVAILABLE;
				}
				char err[512]="";
				if(get_string_from_token(buffer,"{\"error\":", err,'}',0) || get_string_from_token(buffer,"\r\n\r\n", err,'\n',0)){
					snprintf(ocl->ocl_resp->error,BUFFER_SIZE_1K,"%s: %s", httpResponse, err);
					close(socketConn);
					clean_ssl(sslConn);
					return OCL_ERR_MSG_FOUND;
				}
				if(strcmp(httpResponse,"HTTP/1.1 200 OK")==0) return OCL_RETURN_OK;
				if(++reAttempts<3) continue;
				close(socketConn);
				clean_ssl(sslConn);
				return OCL_ERR_UNKNOWN;
			}
		}
	}
	close(socketConn);
	clean_ssl(sslConn);
	return totalBytesReceived;
}

static char encoding_table[]=
{'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H',
		'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
		'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X',
		'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f',
		'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n',
		'o', 'p', 'q', 'r', 's', 't', 'u', 'v',
		'w', 'x', 'y', 'z', '0', '1', '2', '3',
		'4', '5', '6', '7', '8', '9', '+', '/'};

static char *decoding_table=NULL;
static int mod_table[]={0,2,1};

void build_decoding_table() {
	decoding_table = malloc(256);
	for (int i=0;i<64;i++) decoding_table[(unsigned char) encoding_table[i]] = i;
}

int base64_encode(const char* fileName, size_t *outLen, char **encodedData) {
	FILE *f=fopen(fileName, "rb");
	if(f==NULL) return OCL_ERR_IMAGE_FILE;
	fseek(f,0,SEEK_END);
	size_t inLen=ftell(f);
	rewind(f);
	unsigned char *data=malloc(inLen);
	size_t br=fread(data,1,inLen,f);
	if (br!=inLen) {
		sfree(data);
		fclose(f);
		return OCL_ERR_IMAGE_FILE;
	}
	*outLen = 4*((inLen+2)/3);
	*encodedData = malloc(*outLen);
	if(*encodedData==NULL){
		fclose(f);
		sfree(data);
		return OCL_ERR_IMAGE_FILE;
	}
	for(size_t i=0, j=0; i<inLen;) {
		uint32_t octetA=i<inLen ? (unsigned char)data[i++] : 0;
		uint32_t octetB=i<inLen ? (unsigned char)data[i++] : 0;
		uint32_t octetC=i<inLen ? (unsigned char)data[i++] : 0;
		uint32_t triple = (octetA << 0x10) + (octetB << 0x08) + octetC;
		(*encodedData)[j++] = encoding_table[(triple >> 3 * 6) & 0x3F];
		(*encodedData)[j++] = encoding_table[(triple >> 2 * 6) & 0x3F];
		(*encodedData)[j++] = encoding_table[(triple >> 1 * 6) & 0x3F];
		(*encodedData)[j++] = encoding_table[(triple >> 0 * 6) & 0x3F];
	}
	for(int i=0; i<mod_table[inLen % 3]; i++) (*encodedData)[*outLen-1-i]='=';
	fclose(f);
	sfree(data);
	return OCL_RETURN_OK;
}

int OCl_send_chat(OCl *ocl, const char *message, const char *imageFile, void (*callback)(const char *, bool, int)){
	char *imageFileBase64=NULL;
	size_t imageFileSize=0;
	if(imageFile!=NULL){
		int retVal=base64_encode(imageFile, &imageFileSize, &imageFileBase64);
		if(retVal!=OCL_RETURN_OK){
			sfree(imageFileBase64);
			return retVal;
		}
	}
	char *messageParsed=NULL;
	OCl_parse_string(&messageParsed, message);
	char *context=malloc(1), *buf=NULL;
	context[0]=0;
	char const *contextTemplate="{\"role\":\"user\",\"content\":\"%s\"},{\"role\":\"assistant\",\"content\":\"%s\"},";
	Message *temp=ocl->rootStaticContextMessages;
	ssize_t len=0;
	while(temp!=NULL){
		len=strlen(contextTemplate)+strlen(temp->userMessage)+strlen(temp->assistantMessage);
		buf=malloc(len);
		if(buf==NULL){
			sfree(imageFileBase64);
			sfree(messageParsed);
			sfree(context);
			return OCL_ERR_MALLOC;
		}
		memset(buf,0,len);
		snprintf(buf,len,contextTemplate,temp->userMessage,temp->assistantMessage);
		context=realloc(context, strlen(context)+strlen(buf)+1);
		strcat(context,buf);
		temp=temp->nextMessage;
		sfree(buf);
	}
	if(message[strlen(message)-1]!=';'){
		temp=ocl->rootContextMessages;
		while(temp!=NULL){
			len=strlen(contextTemplate)+strlen(temp->userMessage)+strlen(temp->assistantMessage);
			buf=malloc(len);
			if(buf==NULL){
				sfree(imageFileBase64);
				sfree(messageParsed);
				sfree(context);
				return OCL_ERR_MALLOC;
			}
			memset(buf,0,len);
			snprintf(buf,len,contextTemplate,temp->userMessage,temp->assistantMessage);
			context=realloc(context, strlen(context)+strlen(buf)+1);
			strcat(context,buf);
			temp=temp->nextMessage;
			sfree(buf);
		}
	}
	len=
			strlen(ocl->model)
			+sizeof(ocl->temp)
			+sizeof(ocl->maxTokensCtx)
			+strlen(ocl->systemRole)
			+strlen(ocl->tools)
			+strlen(context)
			+strlen(messageParsed)
			+imageFileSize
			+512;
	char *body=malloc(len);
	memset(body,0,len);
	if(imageFileBase64){
		snprintf(body,len,
				"{\"model\":\"%s\","
				"\"messages\":["
				"{\"role\":\"system\",\"content\":\"%s\"},"
				"%s""{\"role\": \"user\",\"content\": \"%s\",\"images\": [\"%s\"]}],"
				"\"tools\": [%s],"
				"\"think\": %s,"
				"\"keep_alive\": %d,"
				"\"stream\": %s,"
				"\"options\": {"
				"\"temperature\": %f,"
				"\"repeat_last_n\": %d,"
				"\"repeat_penalty\": %f,"
				"\"seed\": %d,"
				"\"top_k\": %d,"
				"\"top_p\": %f,"
				"\"min_p\": %f,"
				"\"num_predict\": %d,"
				"\"num_ctx\": %d,"
				"\"stop\": null}}",
				ocl->model,
				ocl->systemRole,
				context,
				messageParsed,
				imageFileBase64,
				ocl->tools,
				ocl->think,
				ocl->keepalive,
				"true",
				ocl->temp,
				ocl->repeat_last_n,
				ocl->repeat_penalty,
				ocl->seed,
				ocl->top_k,
				ocl->top_p,
				ocl->min_p,
				ocl->num_predict,
				ocl->maxTokensCtx);
	}else{
		snprintf(body,len,
				"{\"model\":\"%s\","
				"\"messages\":["
				"{\"role\":\"system\",\"content\":\"%s\"},"
				"%s""{\"role\": \"user\",\"content\": \"%s\"}],"
				"\"tools\": [%s],"
				"\"think\": %s,"
				"\"keep_alive\": %d,"
				"\"stream\": %s,"
				"\"options\": {"
				"\"temperature\": %f,"
				"\"repeat_last_n\": %d,"
				"\"repeat_penalty\": %f,"
				"\"seed\": %d,"
				"\"top_k\": %d,"
				"\"top_p\": %f,"
				"\"min_p\": %f,"
				"\"num_predict\": %d,"
				"\"num_ctx\": %d,"
				"\"stop\": null}}",
				ocl->model,
				ocl->systemRole,
				context,
				messageParsed,
				ocl->tools,
				ocl->think,
				ocl->keepalive,
				"true",
				ocl->temp,
				ocl->repeat_last_n,
				ocl->repeat_penalty,
				ocl->seed,
				ocl->top_k,
				ocl->top_p,
				ocl->min_p,
				ocl->num_predict,
				ocl->maxTokensCtx);
	}
	sfree(imageFileBase64);
	sfree(context);
	len=strlen(ocl->srvAddr)+sizeof(ocl->srvPort)+sizeof((int) strlen(body))+strlen(body)+512;
	char *msg=malloc(len);
	memset(msg,0,len);
	snprintf(msg,len,
			"POST %s HTTP/1.1\r\n"
			"Host: %s\r\n"
			"User-agent: Ollama-C-lient/%s (Linux; x64)\r\n"
			"Accept: */*\r\n"
			"Content-Type: application/json; charset=utf-8\r\n"
			"Authorization: Bearer %s\r\n"
			"Content-Length: %d\r\n\r\n"
			"%s"
			,OCL_ENDPOINT
			,ocl->srvAddr
			,OCL_VERSION
			,ocl->apiKey
			,(int) strlen(body), body);
	sfree(body);
	int retVal=send_message(ocl, msg, callback);
	sfree(msg);
	if(retVal<0){
		sfree(messageParsed);
		return retVal;
	}
	if(!ocl->ocl_resp->done && !oclCanceled){
		sfree(messageParsed);
		return OCL_ERR_PARTIAL_RESPONSE_RECV;
	}
	if(!oclCanceled && retVal>0){
		if(message[strlen(message)-1]!=';' && strcmp(ocl->ocl_resp->content,"")!=0){
			create_new_context_message(ocl, messageParsed, ocl->ocl_resp->content);
			if(ocl->maxHistoryCtx>=0) OCl_save_message(ocl, messageParsed, ocl->ocl_resp->content);
		}
	}
	sfree(messageParsed);
	return OCL_RETURN_OK;
}

int OCl_check_service_status(OCl *ocl){
	char msg[2048]="";
	snprintf(msg,2048,
			"GET / HTTP/1.1\r\n"
			"Host: %s\r\n\r\n",ocl->srvAddr);
	int retVal=0;
	if((retVal=send_message(ocl, msg, NULL))<=0) return retVal;
	return OCL_RETURN_OK;
}

int OCl_check_model_loaded(OCl *ocl){
	char msg[2048]="";
	snprintf(msg,2048,
			"GET /api/ps HTTP/1.1\r\n"
			"Host: %s\r\n\r\n",ocl->srvAddr);
	int retVal=0;
	if((retVal=send_message(ocl, msg, NULL))<0) return retVal;
	if(strstr(ocl->ocl_resp->response,ocl->model)==NULL) return false;
	return true;
}

int OCl_load_model(OCl *ocl, bool load){
	char body[BUFFER_SIZE_1K]="";
	if(load){
		snprintf(body,BUFFER_SIZE_1K,"{\"model\": \"%s\", \"keep_alive\": %d}",ocl->model,ocl->keepalive);
	}else{
		snprintf(body,BUFFER_SIZE_1K,"{\"model\": \"%s\", \"keep_alive\": 0}",ocl->model);
	}
	char msg[2048]="";
	snprintf(msg,2048,
			"POST /api/chat HTTP/1.1\r\n"
			"Host: %s\r\n"
			"Content-Type: application/json\r\n"
			"Content-Length: %d\r\n\r\n"
			"%s",ocl->srvAddr,(int) strlen(body), body);
	int prevRecvTo=ocl->socketRecvTimeout;
	ocl->socketRecvTimeout=120;
	int retVal=0;
	retVal=send_message(ocl, msg, NULL);
	ocl->socketRecvTimeout=prevRecvTo;
	if(retVal<=0) return retVal;
	if(strstr(ocl->ocl_resp->response,"200 OK")!=NULL) return OCL_RETURN_OK;
	if(load) return OCL_ERR_LOADING_MODEL;
	return OCL_ERR_UNLOADING_MODEL;
}

int OCl_get_models(OCl *ocl, char(*models)[512]){
	char body[BUFFER_SIZE_1K]="", msg[2048]="";
	snprintf(msg,2048,
			"GET /api/tags HTTP/1.1\r\n"
			"Host: %s\r\n"
			"Content-Type: application/json\r\n"
			"Content-Length: %d\r\n\r\n"
			"%s",ocl->srvAddr,(int) strlen(body), body);
	int retVal=0;
	if((retVal=send_message(ocl, msg, NULL))<=0) return retVal;
	char *model=strstr(ocl->ocl_resp->response,"\"model\":\"");
	int contModel=0;
	while(model!=NULL){
		size_t cont=0, len=strlen("\"model\":\"");
		for(size_t i=len;(model[i-1]=='\\' || model[i]!='"');i++, cont++) models[contModel][cont]=model[i];
		models[contModel][cont]=0;
		contModel++;
		model[0]=' ';
		model=strstr(model,"\"model\":\"");
	}
	for(int i=0;i<contModel-1;i++){
		for(int j=i;j<contModel;j++){
			if(strcmp(models[i],models[j])>0){
				char buf[255]="";
				strcpy(buf,models[i]);
				strcpy(models[i],models[j]);
				strcpy(models[j],buf);
			}
		}
	}
	return contModel;
}
