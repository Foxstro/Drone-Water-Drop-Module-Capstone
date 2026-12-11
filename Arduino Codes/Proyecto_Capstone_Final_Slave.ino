#include <Servo.h>

int pos=0;
int pos2= 180;
int green=47;
int red=46;
Servo servo0;
Servo servo180;
int trig=12;
int echo=13;
int duration;
unsigned long lastSendTime = 0;
float distance;
float meter;

void setup() {
  Serial.begin(115200);   // PC
  Serial1.begin(115200);  // LoRa module
  Serial2.begin(115200);
  pinMode(trig, OUTPUT);
 digitalWrite(trig, LOW);
 delayMicroseconds(2);
 pinMode(echo, INPUT);
  servo0.attach(7, 525, 2375);
  servo180.attach(6,525,2375);
  servo0.write(0);
  servo180.write(180);

  pinMode(green,OUTPUT);
  pinMode(red,OUTPUT);
  digitalWrite(red,HIGH);
   Serial1.println("AT+SEND=1,6,CLOSED");

    delay(2000);

}


void loop() {

 
   
 
 
   


 

  String message = "";
char byte;
String command ="";
int commas =0;







  while (Serial1.available()) {
  
 // Serial.write(Serial1.read());
  
 byte = Serial1.read();
 message = message + byte;


}
int comma1 = message.indexOf(',');
int comma2 = message.indexOf(',',comma1+1);
int comma3 = message.indexOf(',',comma2+1);

int range = comma3-comma2-1;
int msgStart = comma2+1;



if(message != ""){
  

  for(int i =0;i<range;i++){
  command+=message[msgStart];
 

  msgStart++;}
   Serial.println(command);
 if(command=="OPEN"){
   while (pos < 90&&pos2 > 90){ 
      pos++;
      pos2--;
    // tell servo to go to position in variable 'pos'
    servo0.write(pos);
    servo180.write(pos2);
    // wait 15 ms for servo to reach the position
 //  delay(15); // Wait for 15 millisecond(s)
  

} 

 Serial2.println("AT+SEND=1,6,OPENED");
       digitalWrite(green,HIGH);
            digitalWrite(red,LOW);
 }
if(command =="CLOSE"){
  while (pos > 0 && pos2<180){ 
    pos--;
    pos2++;
     // tell servo to go to position in variable 'pos'
    servo0.write(pos);
    servo180.write(pos2);
    // wait 15 ms for servo to reach the position
    //delay(15); // Wait for 15 millisecond(s)
   
  
}

 Serial2.println("AT+SEND=1,6,CLOSED");
    digitalWrite(red,HIGH);
    digitalWrite(green,LOW);
 

   
}
if(command == "SONIC"){
digitalWrite(trig, HIGH);
 delayMicroseconds(10);

 digitalWrite(trig, LOW);
 duration = pulseIn(echo, HIGH);
 if(duration>=38000){
 Serial.print("Out range");
 }
 else{
 distance = duration/58;
 Serial.print(distance);
 Serial.println("cm");

 }


 Serial2.print("AT+SEND=1,6,U");
 Serial2.println(distance);
 }
/*if(pos<10){
    digitalWrite(red,HIGH);
    digitalWrite(green,LOW);
  
  
}
  
  else{
        digitalWrite(green,HIGH);
            digitalWrite(red,LOW);
  

  }
*/
 
}

  

  /*while (Serial.available()) {
    Serial1.write(Serial.read());

  }*/

  
}